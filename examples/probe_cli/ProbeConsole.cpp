// SPDX-License-Identifier: MIT
#include "ProbeConsole.h"
#include "ConsoleText.h"
#include "ConsoleNumbers.h"
#include "HomeConsoleParser.h"
#include "HomeConsoleFormat.h"
#include "IoQualificationConsole.h"
#include "ConsoleReport.h"
#include "MotorControlRS/Version.h"
#include "MotorControlRS/profiles/ess_rs/Registers.h"
#include "MotorControlRS/profiles/ess_rs/Segments.h"
#include "MotorControlRS/profiles/ess_rs/ControlSettings.h"
#include "MotorControlRS/profiles/ess_rs/Tuning.h"

#include <cstdio>
#include <cstring>
#include <limits>
#include <algorithm>
#include <new>

namespace MotorControlRSExample { namespace Probe {
Action driverAdmissionStatus(const MotorControlRS::Status& status) noexcept {
    using MotorControlRS::Err;
    using MotorControlRS::ESS_RS::DriverError;
    if (status) return Action::OK;
    if (status.code != Err::UNSUPPORTED) return Action::INVALID;
    switch (static_cast<DriverError>(status.detail)) {
    case DriverError::OUTPUT_FUNCTION_UNRESOLVED:
    case DriverError::SEGMENT_SIGN_UNRESOLVED:
    case DriverError::CURRENT_LIMIT_UNRESOLVED:
    case DriverError::CURRENT_BASE_UNRESOLVED:
    case DriverError::TUNING_ACCESS_UNRESOLVED: return Action::UNRESOLVED;
    case DriverError::IO_EFFECTS_REQUIRED:
    case DriverError::CONTROL_EFFECTS_REQUIRED:
    case DriverError::TUNING_EFFECTS_REQUIRED: return Action::INVALID;
    default: return Action::UNSUPPORTED;
    }
}
namespace {
using ConsoleNumbers::number;
using ConsoleReport::append;
using ConsoleReport::appendHex;
using ConsoleReport::boolean;
using ConsoleReport::executionName;
using ConsoleReport::motorOutcome;
using ConsoleReport::hex;

// Commands whose accepted reply names the action result instead of "done".
constexpr const char* ADMITTED[] = {
    "position-interrupt", "home-auxiliary", "motion-profile-start-speed", "motion-profile-stage", "target-pair", "enable",
    "motor-release", "alarm-clear", "position-clear", "stop", "velocity", "home", "driver", "io", "segment",
    "control", "tuning", "group-set", "group-move", "group-stop", "group-read-state", "tl57-jog", "tl57-move",
    "tl57-path", "tl57-home", "tl57-limits", "tl57-io", "tl57-direction", "tl57-serial", "tl57-persistence", "tl57-action", "lc57-action", "lc57-position", "lc57-velocity", "lc57-settings", "lc57-home", "probe",
    "lc57-probe", "tl57-probe", "tl57-read", "lc57-read", "capture-read", "experiment-read", "read-exception",
    "recover", "broadcast", "unconfirmed"};
// Settings and motion commands whose refusal names its input-fact cause.
constexpr const char* SETTING_REFUSALS[] = {
    "driver", "segment", "tuning", "control", "home-auxiliary", "motion-profile-start-speed", "motion-profile-stage", "target-pair",
    "velocity", "home", "group-move", "enable", "io", "position-clear"};

template<std::size_t N>
bool listed(const char* command, const char* const (&names)[N]) {
    for (const char* name : names) if (!std::strcmp(command, name)) return true;
    return false;
}

template<typename Integer>
bool nativeTarget(const char* text, Integer& value) {
    const bool negative = *text == '-';
    uint32_t magnitude = 0;
    if (!number(negative ? text + 1 : text, magnitude) || magnitude > 0x0FFFFFFFu) return false;
    value = negative ? -static_cast<int32_t>(magnitude) : static_cast<int32_t>(magnitude);
    return true;
}

// The read_kind field of a typed read reply, or nullptr for other commands.
const char* readKindField(const char* command) {
    if (!std::strcmp(command, "read-identity")) return ",\"read_kind\":\"identity\"";
    if (!std::strcmp(command, "read-config")) return ",\"read_kind\":\"config\"";
    if (!std::strcmp(command, "read-state")) return ",\"read_kind\":\"state\"";
    if (!std::strcmp(command, "velocity-read")) return ",\"read_kind\":\"velocity_parameters\"";
    if (!std::strcmp(command, "home-read")) return ",\"read_kind\":\"homing_parameters\"";
    return nullptr;
}

// ,"KEY":["default",...] over the first then the second array of sources.
bool wiringSources(char* output, std::size_t capacity, std::size_t& used, const char* key,
                   const WiringSource* first, std::size_t firstCount, const WiringSource* second, std::size_t secondCount) {
    if (!append(output, capacity, used, ",\"%s\":[", key)) return false;
    for (std::size_t i = 0; i < firstCount + secondCount; ++i)
        if (!append(output, capacity, used, "%s\"%s\"", i ? "," : "",
                    wiringSourceName(i < firstCount ? first[i] : second[i - firstCount]))) return false;
    return append(output, capacity, used, "]");
}
// ,"board":null when unlisted, otherwise the immutable board declaration.
bool boardWiring(char* output, std::size_t capacity, std::size_t& used, const BoardWiring& board) {
    if (!board.listed) return append(output, capacity, used, ",\"board\":null");
    return append(output, capacity, used, ",\"board\":{\"inputs\":[%u,%u,%u,%u],\"outputs\":[%u,%u]}",
        static_cast<unsigned>(board.inputs[0]), static_cast<unsigned>(board.inputs[1]), static_cast<unsigned>(board.inputs[2]),
        static_cast<unsigned>(board.inputs[3]), static_cast<unsigned>(board.outputs[0]), static_cast<unsigned>(board.outputs[1]));
}

enum class Command : uint8_t { HELP, VERSION, CONFIG, STATUS, HEALTH, STATS, PROBE, LC57, TL57, CAPTURE_READ, EXPERIMENT_READ, RECOVER, MEMORY, LOAD, DRV, RESULT, CANCEL, RELEASE, READ, PROFILE, CAPS, READ_IDENTITY, READ_CONFIG, READ_STATE, READ_EXCEPTION, MONITOR, AXIS, PREPARE, ENABLE, MOTOR_RELEASE, ALARM_CLEAR, STOP, MOVE, POSITION_CLEAR, VELOCITY, DRIVER, IO, HOME, SEGMENT, CONTROL, TUNING, HOST, COMMUNICATION, PERSISTENCE, MOTION_PROFILE, TARGET_PAIR, DEBUG, DISCOVER, USEADDR, WIRING, MOVE_BY, MOVE_TO, SPEED, ACCEL, DECEL, MOTION, STEPS_PER_TURN, SETTINGS, SUBDIVISION, POSITION, BROADCAST, UNCONFIRMED, GROUP, BENCH, ARM, DISARM };
struct Entry { const char* name; Command command; const char* syntax; const char* effect; bool bus; const char* description; };
const Entry COMMANDS[] = {
    {"moveby", Command::MOVE_BY, "moveby VALUE [steps|deg|turn|mm]", "finite_relative_move_with_readonly_preparation", true, "Move by an amount; default unit is command steps. Round to nearest command step, ties to even."},
    {"moveto", Command::MOVE_TO, "moveto VALUE [steps|deg|turn|mm]", "finite_absolute_move_with_readonly_preparation", true, "Move relative to this boot's stationary zero; no device counter clear or NVS. Round to nearest command step, ties to even. Requires valid position confidence."},
    {"speed", Command::SPEED, "speed [VALUE [rpm]]", "host_intent_applied_by_next_simple_move", false, "Show or set speed for the next move (0..3000 rpm; default 60; zero prevents a move). Position default: <=2000 rpm and <=50000 increments/s; settings shows subdivision limit."},
    {"accel", Command::ACCEL, "accel [VALUE [ms]]", "host_intent_native_ramp_applied_by_next_simple_move", false, "Show or set acceleration ramp time in ms (0..2000 native; position default admits 100..2000)."},
    {"decel", Command::DECEL, "decel [VALUE [ms]]", "host_intent_native_ramp_applied_by_next_simple_move", false, "Show or set deceleration ramp time in ms (0..2000 native; position default admits 100..2000)."},
    {"motion", Command::MOTION, "motion [write|stored]", "inspect_or_select_simple_motion_setup", false, "Choose setup policy: write parameters before start, or explicitly reuse stored parameters."},
    {"subdivision", Command::SUBDIVISION, "subdivision [INTEGER|options]", "typed_drive_subdivision_read_write_with_checked_readback", true, "Read or set motor subdivision (400..51200); options shows useful examples. Automatically checks stopped state and reads back the setting."},
    {"stepsperturn", Command::STEPS_PER_TURN, "stepsperturn POSITIVE_NUMBER", "host_command_scale_only_no_motor_settings", false, "Declare command steps per motor turn for angle conversion."},
    {"discover", Command::DISCOVER, "discover [profile ess_rs|lichuan_lc57bk_rs485|lichuan_tl57_rs485 | manufacturer stepperonline] [addresses FIRST LAST] [tuple BAUD FORMAT] [query-ms 1..5000] [overall-ms 1..60000] [requests 1..256] [results 1..8] [identity] [past-silent] | discover inspect|cancel|restore|finish; max4 distinct tuples (past-silent: one),128bytes,22tokens with @ID; defaults selected endpoint/current tuple,query500ms,overall5000ms,requests16,results8,no identity,no retries; past-silent records zero-RX addresses, settles once per silence (one request) and ends needing recover, restore, finish", "bounded_nonchanging_queries_retained_findings_host_restoration", true, "Find responding drives within explicit address, serial and time limits. LC57BK scans read subdivision only and use 9600/19200/38400 8N1. TL57 scans read the raw version word only. Manufacturer lichuan names two profiles and is refused as ambiguous."},
    {"debug", Command::DEBUG, "debug [off|raw|decoded]", "observe_regular_operations_and_cached_diagnostics", false, "Show diagnostics; select raw or decoded traffic while ordinary commands run."},
    {"position", Command::POSITION, "position interrupt <original-id> | position limits | position limits set RPM RATE RAMP case NAME | position limits default", "qualified_stored_position_start_or_interrupt_ack_only", true, "Retrigger the exact stored native move (acknowledgement does not prove interruption or arrival; use a checked stop to settle motion), or show, install or revoke the named position limits of the selected axis (local, no traffic)."},
    {"target-pair", Command::TARGET_PAIR, "target-pair update ADDRESS EXPECTED TARGET triggers-inhibited | target-pair restore ADDRESS SOURCE_ID triggers-inhibited | target-pair settle ADDRESS SOURCE_ID triggers-inhibited", "active_target_without_start", true, "Update or restore the active order-0 target in native pulses. Settle reads only. Keep external triggers inhibited."},
    {"motion-profile", Command::MOTION_PROFILE, "motion-profile read|inspect|restore|forget | motion-profile stage ACC DEC RPM TARGET_W0 TARGET_W1 ORDER ADDRESS [model firmware] | motion-profile start-speed <native>", "snapshot_restore_or_explicit_native_start_speed_setting", true, "Read, inspect, stage or restore position parameters without starting; set native start speed separately."},
    {"help", Command::HELP, "help [command]", "show_callable_commands", false, "Show all commands once, or detailed syntax for one command."},
    {"version", Command::VERSION, "version", "show_build", false, "Show the firmware version and console protocol."},
    {"config", Command::CONFIG, "config", "show_host_settings", false, "Show the selected address and host communication settings."},
    {"settings", Command::SETTINGS, "settings", "read_actual_motor_settings_and_next_move_choices", true, "Read actual motor settings and show the next move choices together."},
    {"useaddr", Command::USEADDR, "useaddr 1..247", "idle_host_selection_invalidates_dependent_confidence_no_motor_io", false, "Select a host target while idle; this does not change the drive address."},
    {"wiring", Command::WIRING, "wiring [x0|x1|x2|x3|y0|y1 unknown|unconnected|connected]", "declare_external_wiring_only_no_device_assignment_or_io", false, "Declare connected or unconnected terminals without changing their functions. Boot, useaddr and new group members start from the board table; sources show default, board, host or invalid_table."},
    {"host", Command::HOST, "host [baud RATE | fmt 8N1|8N2|8E1|8O1 | set RATE FORMAT | restore | caps]", "settled_host_serial_only_no_motor_settings", false, "Show or change host UART settings; drive settings stay separate."},
    {"communication", Command::COMMUNICATION, "communication [inspect | plan|begin address|baud|format VALUE [address] | host before|requested | confirm before|requested | finish] | communication qualification install FIELD VALUE stationary effects route-back [dip-off] | communication qualification inspect | communication qualification revoke", "explicit_communication_session_no_save_restart_or_replay", true, "Plan and apply a drive communication change, then check its responding endpoint."},
    {"persistence", Command::PERSISTENCE, "persistence [inspect | snapshot | plan|begin save|factory-restore | verify | host before | finish] | persistence qualification install KIND stationary effects route-back backup TOKEN [complete-backup] | persistence qualification inspect | persistence qualification revoke | persistence node record | persistence node restore WORD SOURCE dip-observed | persistence node inspect"
        " | persistence baseline ADDRESS SNAPSHOT stored SOURCE US SPEED ACCEL DECEL BOOT | persistence marker ADDRESS SAVE SPEED BOOT"
        " | persistence restart ADDRESS SAVE MARKER power-cycle SOURCE US BOOT | persistence restore ADDRESS SAVE MARKER no-restart SOURCE US BOOT",
        "one_explicit_save_or_factory_restore_no_retry_or_inferred_durability", true, "Inspect or attempt an explicit save. Supply independent power-cycle evidence to verify fields. Factory restore stays refused."},
    {"status", Command::STATUS, "status", "show_cached_observations", false, "Show cached drive and transport observations, including their age."},
    {"health", Command::HEALTH, "health", "show_cached_health", false, "Show cached health; use read state to refresh observations."},
    {"stats", Command::STATS, "stats [reset]", "show_or_clear_host_counters", false, "Show diagnostic counters; stats reset clears host counters only."},
    {"tl57", Command::TL57, "tl57 probe|read|enable|release|clear-alarm|clear-position|stop|move|jog|velocity|path|home|limits|io|direction|serial|persistence", "tl57_observations_and_actions", true,
        "Use tl57 probe [address], tl57 read versions|state|config [address], tl57 enable|release|clear-alarm [address], "
        "tl57 clear-position triggers-inhibited [address], or tl57 stop normal|emergency [address]. "
        "Both stop kinds check running and speed. Use tl57 move help or tl57 jog help for finite motion syntax "
        "and tl57 path help for stored paths. Use tl57 home help for homing parameters and starts, "
        "and tl57 limits help for soft limits. Use tl57 io help for input and output assignments "
        "and tl57 direction help for direction and subdivision. Use tl57 serial help for the stored address, "
        "format and baud, and tl57 persistence help for save."},
    {"lc57", Command::LC57, "lc57 probe|read|qualify|caps|stop|alarm|position|segment|home|settings|jog|pause", "lc57_reads_facts_and_explicit_actions", true,
        "Use lc57 stop emergency [address], lc57 alarm reset [allow-enable-change] [address], or lc57 position zero [address]. "
        "Emergency stop is an RS485 command and leaves the drive enabled. Alarm reset may release holding torque. "
        "Use lc57 probe, lc57 read config|state|segment|jog|home, lc57 qualify ADDRESS, lc57 caps or lc57 alarm help. "
        "Finite moves overwrite the named segment and keep its delay. Establish stationary and input-trigger facts first. "
        "lc57 position native SLOT abs|rel VALUE RPM ACCEL_MS DECEL_MS MAX_RPM MIN_RAMP_MS ack|observe triggers-inhibited [inputs MASK VALUE] [ADDRESS]. "
        "lc57 position common SLOT abs|cmd|angle VALUE UNIT FRAME RPM ACCEL_MS DECEL_MS MAX_RPM MIN_RAMP_MS SUBDIV SCALE qualified triggers-inhibited [KEY=VALUE...] [ADDRESS]. "
        "Encoder options: encoder=SCALE encoder-basis=motor|load|linear encoder-source=ID encoder-polarity=1|-1 encoder-origin=NATIVE endpoint=encoder:TOLERANCE. "
        "lc57 segment start SLOT MAX_RPM MIN_RAMP_MS ack|observe triggers-inhibited [inputs MASK VALUE] [ADDRESS]. "
        "lc57 segment set SLOT abs|rel TARGET RPM ACCEL_MS DECEL_MS DELAY_MS SUCCESSOR triggers-inhibited [inputs MASK VALUE] [ADDRESS]. "
        "lc57 segment speed SLOT pos|neg DURATION_MS MAX_RPM ack triggers-inhibited [inputs MASK VALUE] [ADDRESS]. "
        "lc57 segment input DI1|DI2|DI3|DI4 trigger|cmd0|cmd1|cmd2 PRIOR triggers-inhibited [inputs MASK VALUE] [ADDRESS]. "
        "lc57 settings read FIELD [ADDRESS] or lc57 settings set FIELD VALUE triggers-inhibited MASK LEVELS "
        "[commissioning] [encoder-calibrated] [input-wiring] [output DOx no|nc LOAD] [prior RAW] [ADDRESS]. "
        "Power-on home uses future-home METHOD NO_MASK plus home-origin DIx, home-limit DIx or home-index as applicable. "
        "lc57 settings address NEW BAUD CHECK_DELAY_MS BUDGET_MS software-dip endpoint-vacant route-back triggers-inhibited MASK LEVELS OLD. "
        "lc57 settings save effects-qualified triggers-inhibited MASK LEVELS [ADDRESS]. "
        "lc57 settings factory-restore effects-qualified isolated restart-controlled route-back backup TOKEN triggers-inhibited MASK LEVELS [ADDRESS]. "
        "lc57 home stage|ack|detect METHOD POSITION HIGH_RPM LOW_RPM ACCEL_MS DECEL_MS [DETECT_MS] "
        "fixture-qualified triggers-inhibited MASK LEVELS NO_MASK [origin DIx] [limit DIx] [index] [ADDRESS]. "
        "lc57 jog native pos|neg SPEED_WORD ACCEL_MS DECEL_MS DURATION_MS MAX_WORD MIN_RAMP_MS triggers-inhibited [inputs MASK VALUE] [ADDRESS]. "
        "lc57 jog rpm pos|neg RPM ACCEL_MS DECEL_MS DURATION_MS MAX_WORD MIN_RAMP_MS WORDS_PER_RPM qualified triggers-inhibited [inputs MASK VALUE] [ADDRESS]. "
        "lc57 stop normal applies to an owned jog before its stop was sent. lc57 pause applies to an owned active finite position; use emergency stop to settle it."},
    {"probe", Command::PROBE, "probe [address]", "read_model_word_only", true, "Read one model word to check communication."},
    {"capture-read", Command::CAPTURE_READ, "capture-read [address]", "read_0x0130_16_words_for_capture_qualification", true, "Read a fixed 16-word window for transport timing diagnostics."},
    {"experiment-read", Command::EXPERIMENT_READ, "experiment-read [address]", "read_0x003B_2_words_d8_experiment", true, "D8 experiment: read 0x003B/0x003C once; access evidence only, no write."},
    {"read", Command::READ, "read identity|config|state [address]", "checked_nonchanging_read", true, "Refresh drive identity, configuration or state through checked reads."},
    {"profile", Command::PROFILE, "profile list", "list_available_profiles", false, "List available drive profiles."},
    {"driver", Command::DRIVER, "driver read [address] | driver set field integer [field integer ...] [address]", "typed_drive_settings_with_checked_readback", true, "Read or update supported drive settings and check their readback."},
    {"io", Command::IO, "io read [address] | io set input-polarity|x0|x1|x2|x3|output-polarity|y0|y1|custom value [field value ...] [address]; none assigns function 0", "explicit_typed_terminal_settings_and_readback", true, "Read or update terminal functions and polarity; none selects function zero."},
    {"segment", Command::SEGMENT, "segment position|speed|start INDEX read [address] | segment position|speed|start INDEX set FIELD INTEGER [FIELD INTEGER ...] [address]", "indexed_stored_records_only_external_execution", true, "Read or update stored segment settings; this does not execute a segment."},
    {"control", Command::CONTROL, "control read [address] | control set algorithm|encoder-resolution|maximum-effective-current|closed-maximum-current|closed-base-current|open-maximum-current|lock-current|lock-delay INTEGER [address] (one field per request); algorithm open-loop|algorithm-1", "stopped_native_control_settings_and_checked_readback", true, "Read or update supported control settings while the drive is stopped."},
    {"tuning", Command::TUNING, "tuning filters|current-loop|la|collision read [address] | tuning GROUP set FIELD INTEGER [address] (one field per request) | tuning candidates [check control|GROUP FIELD INTEGER [address] | threshold 4001..65535 | reset]; filters: input-filter pulse-low-pass deviation-threshold arrival-window arrival-time pulse-mean; current-loop: multiplier kp ki kc; la: kp1 kv1 node1 kp2 kv2 node2 kvf position-ki; collision: threshold current", "qualified_stopped_native_tuning_and_checked_readback", true, "Read or update named filter, current-loop, LA or collision parameters."},
    {"home", Command::HOME, "home methods | home read [address] | home restore SNAPSHOT_ID|inspect | home auxiliary <0..11> | home method search_native return_native ramp_native zero|OFFSET [address]", "checked_parameter_read_auxiliary_setting_or_qualified_homing", true, "Read homing parameters, select auxiliary configuration, list methods or request qualified homing."},
    {"enable", Command::ENABLE, "enable [address]", "request_enable_then_observe_flags", true, "Request motor enable and observe the resulting flags."},
    {"motor-release", Command::MOTOR_RELEASE, "motor-release [address] | motor-release after-stop ID mechanics-permit-release triggers-inhibited", "request_release_then_observe_flags", true, "Request motor release; after-stop requires explicit mechanical and trigger facts."},
    {"alarm-clear", Command::ALARM_CLEAR, "alarm-clear [address]", "request_clear_resettable_alarm_then_observe_flags", true, "Request alarm clearing and check the drive flags."},
    {"stop", Command::STOP, "stop normal|fast [address]", "priority_stop_with_explicit_policy_then_observe_flags", true, "normal: stop with deceleration; fast: ESS emergency stop without the ramp. An admitted ordinary stop may recover once before its first send; target, tuple, lease and capacity checks still apply. A sent stop whose reply is lost is never resent; stop fast can escalate a running stop normal."},
    {"move", Command::MOVE, "move relative|absolute value unit frame native_rpm configured [setup write|verify|stored] [basis actual|commanded|queued] [round mode error [approx error]] [address] | move angle value unit frame positive|negative|shortest reject|positive|negative native_rpm configured [setup write|verify|stored] [round mode error [approx error]] [address]", "finite_move_through_public_coordinate_preparation", true, "Advanced move: explicit frame, rounding and setup policy; ordinary moves use moveby/moveto."},
    {"position-clear", Command::POSITION_CLEAR, "position-clear [address]", "explicit_device_position_zero_only", true, "Explicitly set the drive position counter to zero."},
    {"velocity", Command::VELOCITY, "velocity read [address] | velocity restore SNAPSHOT_ID|inspect | velocity jog set SPEED ACCEL DECEL|inspect | velocity limits [qualify RPM ACCEL DECEL SUBDIVISION DURATION_MS normal|fast|raise|reset] | velocity value rpm|steps/s|fullsteps/s|counts/s|turns/s|deg/s|rad/s|mm/s native|motor|load duration_ms configured|accel acc dec rpm/s|unit/s2 normal|fast [round mode error [approx error]] [ramp-round mode] [address]", "checked_parameter_read_or_finite_serial_velocity_with_explicit_stop", true, "Read native velocity parameters or request finite velocity with an explicit stop policy."},
    {"monitor", Command::MONITOR, "monitor [off | interval_ms count]", "finite_nonconsuming_state_polling", true, "Read drive state a finite number of times; off ends local polling."},
    {"caps", Command::CAPS, "caps", "show_implemented_routes_and_explicit_capability_gaps", false, "Show implemented operations and unsupported or unresolved capabilities."},
    {"axis", Command::AXIS, "axis config [set field value [maximum]] | axis origin exact_native", "configure_host_coordinates_only", false, "Configure host coordinates, units and origin without motor traffic."},
    {"prepare", Command::PREPARE, "prepare absolute value unit frame [round [max_error [radian_error]]] | prepare relative value unit frame basis [round [max_error [radian_error]]] | prepare angle value unit frame path tie [round [max_error [radian_error]]]", "preview_public_target_arithmetic_without_motion", false, "Preview coordinate conversion and rounding without moving the motor."},
    {"recover", Command::RECOVER, "recover", "recover_host_transport_only", false, "Recover the host transport; this does not stop or reset the motor. A held stop is sent afterwards; nothing else resumes."},
    {"memory", Command::MEMORY, "memory", "show_cached_memory", false, "Show cached memory and stack measurements."},
    {"load", Command::LOAD, "load [work_us owner_delay_us console_bytes]", "configure_or_report_host_load", false, "Show or configure the optional host workload used for timing checks."},
    {"drv", Command::DRV, "drv", "show_owner_queue_and_output", false, "Show the bus owner, queues, retained results and console pressure."},
    {"result", Command::RESULT, "result [operation_id]", "inspect_retained_result_without_consuming", false, "Inspect an operation without consuming its retained result."},
    {"cancel", Command::CANCEL, "cancel [operation_id]", "cancel_local_work_not_motor_stop", false, "Cancel local work; use stop to request a motor stop."},
    {"group", Command::GROUP, "group show|status|clear | group set ADDR [ADDR ...] (1..15) | group wiring ADDR x0|x1|x2|x3|y0|y1 unknown|unconnected|connected | group read state | group move relative value unit frame native_rpm configured [setup write|verify] [start staged|sequential] on-failure leave|stop normal|stop fast | group stop normal|fast | group plan begin [start staged|sequential] on-failure leave|stop normal|stop fast | group plan add ADDR relative|absolute value unit frame native_rpm configured [setup write|verify] | group plan show|clear|submit | group axis ADDR config|config set field value [maximum]|origin native|prepare request | group reference ADDR declaration binding config config_read state_read native max_age_us command-coordinate-qualified | group reference ADDR revoke | group start-speed inspect ADDRESS | group start-speed install ADDRESS DECLARATION BINDING CONFIG SERIAL RAW_WORD MIN_RPM", "unicast_drive_group_independent_member_operations", true, "Declare up to 15 drives. A member plan stays inert until complete and explicitly submitted. Each member keeps its own coordinates, request and result."},
    {"arm", Command::ARM, "arm position x0|x1|x2|x3 relative|absolute-by STEPS RPM [group] [poll-ms 20..500] [window-ms 100..30000] | arm position xN absolute TARGET RPM [poll-ms ..] [window-ms ..] | arm trigger ID mosfet1|mosfet2 WIDTH_MS (20..5000) | arm segment xN relative RECORD (1..8; 1..4 with pt2-deadman) [pin3|pt2-deadman] [group] [poll-ms ..] [window-ms ..] (absolute refuses: pt_absolute_unresolved) | arm velocity xN [poll-ms ..] [window-ms ..] | arm pv xN RECORD pin3|pv2-deadman|pv-pt-mix [group] [poll-ms ..] [window-ms ..] | arm inspect ID | arm home xN (refused)", "input_start_stage_one_owned_pulse_observe_attribute", true, "Input-started motion: stage a function 7 start without a start word, or arm a stored PT record (function 12), the stored JOG speed (functions 8-10) or a stored PV record (function 13) selected by held PIN inputs, pulse one owned bench output once, then attribute the start from fresh drive samples."},
    {"disarm", Command::DISARM, "disarm ID", "close_input_start_observation_no_stop_no_assignment_change", false, "Close an input-start session and turn its owned output off; it does not stop the drive or change the assignment."},
    {"bench", Command::BENCH, "bench | bench on relay1|relay2|mosfet1|mosfet2 HOLD_MS | bench off [relay1|relay2|mosfet1|mosfet2] | bench clear", "bench_fixture_outputs_and_input_no_bus_traffic", false, "Bench fixture only: switch board outputs wired to drive inputs and read the wired drive output. Each on lasts 1..60000 ms, then turns off; any stop turns all off."},
    {"broadcast", Command::BROADCAST, "broadcast accel 300|301 | broadcast start relative | broadcast stop normal|fast", "fixture_only_unconfirmed_address_0_frame_then_silent_window", true, "Bench fixture only: send one fixed address-0 frame to every drive, then listen 200 ms. No drive confirms it; read each drive back."},
    {"unconfirmed", Command::UNCONFIRMED, "unconfirmed ADDRESS probe | unconfirmed ADDRESS baud 115200 stationary route-back | unconfirmed ADDRESS save stationary route-back", "fixture_only_unread_unicast_frame_then_silent_window", true, "Bench fixture only: send one checked-built frame to ADDRESS once and keep every byte of a 200 ms window unread. For a drive whose replies are unreadable at the active tuple. Nothing confirms it; a checked read at the intended tuple does."},
    {"release", Command::RELEASE, "release operation_id", "release_retained_terminal_result", false, "Release an inspected terminal result to free its storage."}
};
const Entry IDENTITY_ENTRY = {"read-identity", Command::READ_IDENTITY, "read identity [address]", "checked_identity_read", true, "Read drive identity."};
const Entry CONFIG_ENTRY = {"read-config", Command::READ_CONFIG, "read config [address]", "checked_configuration_read", true, "Read drive configuration."};
const Entry STATE_ENTRY = {"read-state", Command::READ_STATE, "read state [address]", "checked_nonconsuming_state_read", true, "Read drive state."};
// Function manual p11: the three FC03 requests it answers with exception codes 3, 5 and 6.
const Entry EXCEPTION_ENTRY = {"read-exception", Command::READ_EXCEPTION, "read exception 3|5|6 [address]", "documented_fc03_exception_example_nonchanging", true, "Send one documented FC03 exception example and report the drive's answer."};
namespace Ess = MotorControlRS::ESS_RS;

const char* exceptionRequestName(uint8_t example) {
    switch (static_cast<Ess::ExceptionRead>(example)) {
    case Ess::ExceptionRead::EMPTY_ADDRESS: return "empty_address";
    case Ess::ExceptionRead::READ_COUNT: return "read_count";
    case Ess::ExceptionRead::WRITE_ONLY: return "write_only";
    }
    return "unknown";
}

const char* tuningName(Ess::DriverGroup group) {
    switch (group) {
    case Ess::DriverGroup::FILTERS: return "filters";
    case Ess::DriverGroup::CURRENT_LOOP: return "current_loop";
    case Ess::DriverGroup::LA: return "la";
    case Ess::DriverGroup::COLLISION: return "collision";
    default: return "unknown";
    }
}
bool tuningGroup(const char* token, Ess::DriverGroup& group) {
    if (!std::strcmp(token,"filters")) group=Ess::DriverGroup::FILTERS;
    else if (!std::strcmp(token,"current-loop")) group=Ess::DriverGroup::CURRENT_LOOP;
    else if (!std::strcmp(token,"la")) group=Ess::DriverGroup::LA;
    else if (!std::strcmp(token,"collision")) group=Ess::DriverGroup::COLLISION;
    else return false;
    return true;
}
const char* tuningField(Ess::DriverGroup group, std::size_t slot) {
    const char* filters[]={"input-filter","pulse-low-pass","deviation-threshold","arrival-window","arrival-time","pulse-mean"};
    const char* current[]={"multiplier","kp","ki","kc"};
    const char* la[]={"kp1","kv1","node1","kp2","kv2","node2","kvf","position-ki"};
    const char* collision[]={"threshold","current"};
    if (slot>=Ess::tuningFieldCount(group)) return "";
    return group==Ess::DriverGroup::FILTERS?filters[slot]:group==Ess::DriverGroup::CURRENT_LOOP?current[slot]:group==Ess::DriverGroup::LA?la[slot]:collision[slot];
}

// Bench fixture state. Output times are the commanded GPIO changes; input
// edges carry the level read in the interrupt. Neither is a motor observation.
bool benchView(char* output, std::size_t capacity, std::size_t& used, const MotorControlRSExample::BenchIo::View& view) {
    namespace Bench = MotorControlRSExample::BenchIo;
    if (!append(output, capacity, used, ",\"ready\":%s,\"now_us\":%llu,\"outputs\":[", boolean(view.ready),
            static_cast<unsigned long long>(view.nowUs))) return false;
    for (uint8_t i = 0; i < Bench::OUTPUTS; ++i) {
        const Bench::OutputView& item = view.outputs[i];
        if (!append(output, capacity, used,
                "%s{\"name\":\"%s\",\"gpio\":%d,\"active\":%s,\"hold_ms\":%lu,\"ons\":%lu,\"on_us\":%llu,\"off_us\":%llu,\"due_us\":%llu,\"off_reason\":\"%s\"}",
                i ? "," : "", Bench::outputName(i), item.gpio, boolean(item.active),
                static_cast<unsigned long>(item.holdMs), static_cast<unsigned long>(item.ons),
                static_cast<unsigned long long>(item.onUs), static_cast<unsigned long long>(item.offUs),
                static_cast<unsigned long long>(item.dueUs), Bench::offReasonName(item.offReason))) return false;
    }
    const Bench::InputView& input = view.input;
    if (!append(output, capacity, used,
            "],\"input\":{\"name\":\"%s\",\"gpio\":%d,\"known\":%s,\"active\":%s,\"edges\":%lu,\"overwritten\":%lu,\"recent\":[",
            Bench::inputName(), input.gpio, boolean(input.known), boolean(input.known && input.active),
            static_cast<unsigned long>(input.edges), static_cast<unsigned long>(input.overwritten))) return false;
    for (std::size_t i = 0; i < input.recent && i < Bench::RECENT_EDGES; ++i)
        if (!append(output, capacity, used, "%s[%llu,%s]", i ? "," : "",
                static_cast<unsigned long long>(input.recentEdges[i].atUs), boolean(input.recentEdges[i].active))) return false;
    return append(output, capacity, used, "]},\"bus_traffic\":false,\"motion_command\":false}");
}

const char* readName(Ess::ReadKind kind) {
    switch (kind) {
    case Ess::ReadKind::IDENTITY: return "identity";
    case Ess::ReadKind::CONFIG: return "config";
    case Ess::ReadKind::STATE: return "state";
    case Ess::ReadKind::VELOCITY_PARAMETERS: return "velocity_parameters";
    case Ess::ReadKind::HOMING_PARAMETERS: return "homing_parameters";
    }
    return "unknown";
}
const char* readCommandName(Ess::ReadKind kind) {
    switch (kind) {
    case Ess::ReadKind::IDENTITY: return "read-identity";
    case Ess::ReadKind::CONFIG: return "read-config";
    case Ess::ReadKind::STATE: return "read-state";
    case Ess::ReadKind::VELOCITY_PARAMETERS: return "velocity-read";
    case Ess::ReadKind::HOMING_PARAMETERS: return "home-read";
    }
    return "unknown";
}
const char* readState(MotorControlRS::ReadState state) {
    switch (state) { case MotorControlRS::ReadState::EMPTY: return "empty";
    case MotorControlRS::ReadState::ACTIVE: return "active";
    case MotorControlRS::ReadState::SUCCEEDED: return "succeeded";
    case MotorControlRS::ReadState::FAILED: return "failed"; } return "unknown";
}
const char* readOutcome(MotorControlRS::ReadOutcome outcome) {
    switch (outcome) { case MotorControlRS::ReadOutcome::NONE: return "none";
    case MotorControlRS::ReadOutcome::SUCCESS: return "success";
    case MotorControlRS::ReadOutcome::REPLY_ERROR: return "reply_error";
    case MotorControlRS::ReadOutcome::TRANSPORT_ERROR: return "transport_error";
    case MotorControlRS::ReadOutcome::CANCELLED: return "cancelled";
    case MotorControlRS::ReadOutcome::DEADLINE: return "deadline";
    case MotorControlRS::ReadOutcome::TIMING_UNQUALIFIED: return "timing_unqualified"; } return "unknown";
}
const char* driverOutcome(Ess::DriverOutcome outcome) {
    switch (outcome) {
    case Ess::DriverOutcome::NONE: return "none";
    case Ess::DriverOutcome::SUCCESS: return "success";
    case Ess::DriverOutcome::REPLY_ERROR: return "reply_error";
    case Ess::DriverOutcome::TRANSPORT_ERROR: return "transport_error";
    case Ess::DriverOutcome::CANCELLED: return "cancelled";
    case Ess::DriverOutcome::DEADLINE: return "deadline";
    case Ess::DriverOutcome::TIMING_UNQUALIFIED: return "timing_unqualified";
    case Ess::DriverOutcome::UNCONFIRMED_RESPONSE: return "unconfirmed_response";
    case Ess::DriverOutcome::READBACK_MISMATCH: return "readback_mismatch";
    case Ess::DriverOutcome::UPDATE_NOT_ADMITTED: return "update_not_admitted";
    } return "unknown";
}

bool parseFormat(const char* token, HostFormat& value) {
    for (uint8_t i = 0; i < 4; ++i) {
        const auto format = static_cast<HostFormat>(i);
        if (!std::strcmp(token, formatName(format))) { value = format; return true; }
    }
    return false;
}
bool supports(const HostSnapshot& state, const HostTuple& tuple) {
    if (!reviewedHostTuple(tuple)) return false;
    const auto format = static_cast<uint8_t>(tuple.format);
    if (format >= 4 || !state.supportedFormats[format]) return false;
    for (uint32_t baud : state.supportedBauds) if (baud && baud == tuple.baud) return true;
    return false;
}
const char* hostFailure(HostFailure failure) {
    switch (failure) { case HostFailure::NONE: return "none"; case HostFailure::ADAPTER: return "adapter";
    case HostFailure::RUNNER: return "runner"; case HostFailure::RESTORE: return "restore"; }
    return "unknown";
}
bool hostTuple(char* output, std::size_t capacity, std::size_t& used, const HostTuple& tuple) {
    return append(output, capacity, used, "{\"baud\":%lu,\"format\":\"%s\"}",
                  static_cast<unsigned long>(tuple.baud), formatName(tuple.format));
}
bool hostState(char* output, std::size_t capacity, std::size_t& used, const HostSnapshot& state) {
    if (!append(output, capacity, used, ",\"original\":") || !hostTuple(output, capacity, used, state.original) ||
        !append(output, capacity, used, ",\"requested\":") || !hostTuple(output, capacity, used, state.requested) ||
        !append(output, capacity, used, ",\"active\":") || !hostTuple(output, capacity, used, state.active) ||
        !append(output, capacity, used, ",\"active_known\":%s,\"blocked\":%s,\"configuring\":%s,\"serial_generation\":%lu,\"actual_baud\":%lu,\"failure\":\"%s\",\"device_settings_changed\":false,\"supported_bauds\":[",
            state.activeKnown ? "true" : "false", state.blocked ? "true" : "false", state.configuring ? "true" : "false",
            static_cast<unsigned long>(state.generation), static_cast<unsigned long>(state.actualBaud), hostFailure(state.failure))) return false;
    bool comma = false;
    for (uint32_t baud : state.supportedBauds) if (baud) {
        if (!append(output, capacity, used, "%s%lu", comma ? "," : "", static_cast<unsigned long>(baud))) return false;
        comma = true;
    }
    if (!append(output, capacity, used, "],\"supported_formats\":[")) return false;
    comma = false;
    for (uint8_t i = 0; i < 4; ++i) if (state.supportedFormats[i]) {
        if (!append(output, capacity, used, "%s\"%s\"", comma ? "," : "", formatName(static_cast<HostFormat>(i)))) return false;
        comma = true;
    }
    const auto& t = state.timing;
    return append(output, capacity, used, "],\"timing\":{\"character_min_us\":%lu,\"character_max_us\":%lu,\"stop_guard_us\":%lu,\"capture_period_us\":%lu,\"gap15_us\":%lu,\"gap35_us\":%lu,\"reply_gap_us\":%lu,\"response_timeout_us\":%lu,\"request_timeout_us\":%lu,\"recovery_guard_us\":%lu,\"tx_timeout_us\":%lu}}",
        static_cast<unsigned long>(t.characterMinUs), static_cast<unsigned long>(t.characterMaxUs),
        static_cast<unsigned long>(t.stopGuardUs), static_cast<unsigned long>(t.capturePeriodUs),
        static_cast<unsigned long>(t.runner.gap15Us), static_cast<unsigned long>(t.runner.gap35Us),
        static_cast<unsigned long>(t.replyGapUs), static_cast<unsigned long>(t.responseTimeoutUs),
        static_cast<unsigned long>(t.requestTimeoutUs), static_cast<unsigned long>(t.recoveryGuardUs),
        static_cast<unsigned long>(t.runner.txTimeoutUs));
}

bool stateValue(char* output, std::size_t capacity, std::size_t& used, const Ess::StateObservation& v) {
    if (!append(output, capacity, used, "{\"block\":%u,\"config_operation_id\":%lu,", static_cast<unsigned>(v.block), static_cast<unsigned long>(v.configOperationId))) return false;
    switch (v.block) {
    case Ess::StateBlock::MOTION:
        return append(output, capacity, used,
            "\"raw_alarm\":%u,\"alarm_known\":%s,\"raw_motion\":%u,\"unknown_motion_bits\":%u,\"in_position\":%s,\"homing_complete\":%s,\"running\":%s,\"alarm_flag\":%s,\"released\":%s,\"enabled\":%s,\"positive_soft_limit\":%s,\"negative_soft_limit\":%s}",
            v.rawAlarm, v.alarmKnown ? "true" : "false", v.rawMotion, v.unknownMotionBits,
            v.inPosition ? "true" : "false", v.homingComplete ? "true" : "false", v.running ? "true" : "false", v.alarmFlag ? "true" : "false",
            v.released ? "true" : "false", v.enabled ? "true" : "false", v.positiveSoftLimit ? "true" : "false", v.negativeSoftLimit ? "true" : "false");
    case Ess::StateBlock::IO:
        return append(output, capacity, used,
            "\"raw_inputs\":%u,\"raw_outputs\":%u,\"unknown_input_bits\":%u,\"unknown_output_bits\":%u,\"inputs\":[%s,%s,%s,%s],\"outputs\":[%s,%s],\"levels\":\"logical_valid_not_voltage\"}",
            v.rawInputs, v.rawOutputs, v.unknownInputBits, v.unknownOutputBits,
            v.inputs[0] ? "true" : "false", v.inputs[1] ? "true" : "false", v.inputs[2] ? "true" : "false", v.inputs[3] ? "true" : "false",
            v.outputs[0] ? "true" : "false", v.outputs[1] ? "true" : "false");
    case Ess::StateBlock::FEEDBACK:
        return append(output, capacity, used,
            "\"position_words\":[%u,%u],\"raw_speed\":%u,\"pair_known\":%s,\"raw_position\":%lu,\"position_source\":%u,\"word_order_resolution\":%u,\"position_source_resolution\":%u,\"position_signed_resolution\":%u,\"position_scale_resolution\":%u,\"speed_signed_resolution\":%u,\"speed_unit_resolution\":%u,\"physical_units\":\"unresolved\",\"raw_encoder_counts\":null}",
            v.rawPositionWords[0], v.rawPositionWords[1], v.rawSpeed, v.pairKnown ? "true" : "false", static_cast<unsigned long>(v.rawPosition),
            static_cast<unsigned>(v.positionSource), static_cast<unsigned>(v.wordOrderResolution), static_cast<unsigned>(v.positionSourceResolution),
            static_cast<unsigned>(v.positionSignedResolution), static_cast<unsigned>(v.positionScaleResolution), static_cast<unsigned>(v.speedSignedResolution), static_cast<unsigned>(v.speedUnitResolution));
    }
    return false;
}

namespace Core = MotorControlRS;
using ConsoleNumbers::allowance;
using ConsoleNumbers::anglePath;
using ConsoleNumbers::coordinateFrame;
using ConsoleNumbers::halfTurnTie;
using ConsoleNumbers::positionUnit;
using ConsoleNumbers::rounding;
using ConsoleNumbers::unitName;
Core::Status axisArgument() {
    return Core::Status(Core::Err::INVALID_CONFIG, static_cast<int32_t>(Core::AxisError::INVALID_ARGUMENT), "invalid axis arguments");
}
bool rateUnit(const char* text, Core::VelocityUnit& output) {
    if (std::strcmp(text, "rpm") == 0) { output = Core::VelocityUnit(Core::PositionUnit::TURNS, Core::TimeUnit::MINUTE); return true; }
    if (std::strcmp(text, "turns/s") == 0) { output = Core::VelocityUnit(Core::PositionUnit::TURNS); return true; }
    for (unsigned i = 0; i < 7; ++i) {
        char name[20]; std::snprintf(name, sizeof(name), "%s/s", unitName(static_cast<Core::PositionUnit>(i)));
        if (std::strcmp(text, name) == 0) { output = Core::VelocityUnit(static_cast<Core::PositionUnit>(i)); return true; }
    }
    return false;
}
bool accelerationUnit(const char* text, Core::AccelerationUnit& output) {
    if (std::strcmp(text, "rpm/s") == 0) { output = Core::AccelerationUnit(Core::PositionUnit::TURNS, Core::TimeUnit::MINUTE, Core::TimeUnit::SECOND); return true; }
    for (unsigned i = 0; i < 7; ++i) {
        char name[20]; std::snprintf(name, sizeof(name), "%s/s2", unitName(static_cast<Core::PositionUnit>(i)));
        if (std::strcmp(text, name) == 0) { output = Core::AccelerationUnit(static_cast<Core::PositionUnit>(i)); return true; }
    }
    return false;
}
bool relativeBasis(const char* text, Core::RelativeBasis& output) {
    if (std::strcmp(text, "actual") == 0) output = Core::RelativeBasis::ACTUAL;
    else if (std::strcmp(text, "commanded") == 0) output = Core::RelativeBasis::COMMANDED;
    else if (std::strcmp(text, "queued") == 0) output = Core::RelativeBasis::QUEUED;
    else return false;
    return true;
}
const char* moveKind(const Core::PositionRequest& request) {
    return request.wrapped ? "angle" : request.relative ? "relative" : "absolute";
}
const char* moveCommand(const Core::PositionRequest& request) {
    return request.wrapped ? "move-angle" : request.relative ? "move-relative" : "move-absolute";
}
Core::Status axisRequest(const char* const* tokens, std::size_t count, bool prepare, AxisCommand& output) {
    if (prepare) {
        if (count < 4 || count > 9) return axisArgument();
        output.kind = AxisCommandKind::PREPARE;
        auto& p = output.position;
        if (std::strcmp(tokens[0], "relative") == 0) p.relative = true;
        else if (std::strcmp(tokens[0], "absolute") == 0) p.relative = false;
        else if (std::strcmp(tokens[0], "angle") == 0) { p.relative = false; p.wrapped = true; }
        else return axisArgument();
        auto status = Core::parseExactNumber(tokens[1], p.value);
        if (!status) return status;
        if (!positionUnit(tokens[2], p.unit) || !coordinateFrame(tokens[3], p.frame)) return axisArgument();
        std::size_t next = 4;
        if (p.wrapped) {
            if (next + 2 > count || !anglePath(tokens[next], p.path) || !halfTurnTie(tokens[next + 1], p.tie)) return axisArgument();
            next += 2;
        }
        if (p.relative) {
            if (next >= count || !relativeBasis(tokens[next++], p.basis)) return axisArgument();
        }
        if (next < count && !rounding(tokens[next++], p.rounding)) return axisArgument();
        if (next < count) { status = allowance(tokens[next++], p.maximumQuantizationError); if (!status) return status; }
        if (next < count) {
            status = allowance(tokens[next++], p.maximumApproximationError); if (!status) return status;
            if (p.unit != Core::PositionUnit::RADIANS || p.maximumApproximationError <= 0) return axisArgument();
            p.approximate = true;
        }
        return next == count ? Core::Ok() : axisArgument();
    }
    if (count == 1 && std::strcmp(tokens[0], "config") == 0) return Core::Ok();
    if (count == 2 && std::strcmp(tokens[0], "origin") == 0) {
        output.kind = AxisCommandKind::ORIGIN;
        const auto status = Core::parseExactNumber(tokens[1], output.value);
        return status && output.value.denominator != 1 ? axisArgument() : status;
    }
    if (count < 4 || count > 5 || std::strcmp(tokens[0], "config") != 0 || std::strcmp(tokens[1], "set") != 0) return axisArgument();
    const char* names[] = {"command", "gear", "fullsteps", "lead", "encoder-scale", "encoder-id", "encoder-basis", "encoder-polarity", "polarity", "position-unit", "velocity-unit", "acceleration-unit", "native-limits", "soft-limits", "relative-bases"};
    unsigned field = 0;
    for (; field < 15 && std::strcmp(tokens[2], names[field]) != 0; ++field) {}
    if (field == 15) return axisArgument();
    output.kind = AxisCommandKind::CONFIGURE;
    output.field = static_cast<AxisField>(field);
    const bool limits = output.field == AxisField::NATIVE_LIMITS || output.field == AxisField::SOFT_LIMITS;
    const bool scale = field <= static_cast<unsigned>(AxisField::ENCODER_SCALE);
    if (std::strcmp(tokens[3], "none") == 0 && (scale || output.field == AxisField::SOFT_LIMITS) && count == 4) {
        output.clear = true; return Core::Ok();
    }
    if (count != (limits ? 5U : 4U)) return axisArgument();
    switch (output.field) {
    case AxisField::POSITION_UNIT: return positionUnit(tokens[3], output.positionUnit) ? Core::Ok() : axisArgument();
    case AxisField::VELOCITY_UNIT: return rateUnit(tokens[3], output.velocityUnit) ? Core::Ok() : axisArgument();
    case AxisField::ACCELERATION_UNIT: return accelerationUnit(tokens[3], output.accelerationUnit) ? Core::Ok() : axisArgument();
    case AxisField::ENCODER_BASIS:
        return ConsoleNumbers::encoderBasis(tokens[3], output.encoderBasis) ? Core::Ok() : axisArgument();
    default: break;
    }
    auto status = Core::parseExactNumber(tokens[3], output.value);
    if (!status) return status;
    if (scale) {
        if (output.value.numerator <= 0 || static_cast<uint64_t>(output.value.numerator) > UINT32_MAX || output.value.denominator > UINT32_MAX) return axisArgument();
    } else if (output.value.denominator != 1) return axisArgument();
    if (limits) {
        status = Core::parseExactNumber(tokens[4], output.secondValue);
        if (!status) return status;
        if (output.secondValue.denominator != 1 || output.value.numerator > output.secondValue.numerator) return axisArgument();
    }
    if ((output.field == AxisField::POLARITY || output.field == AxisField::ENCODER_POLARITY) && output.value.numerator != -1 && output.value.numerator != 1) return axisArgument();
    if (output.field == AxisField::ENCODER_ID && (output.value.numerator < 0 || static_cast<uint64_t>(output.value.numerator) > UINT32_MAX)) return axisArgument();
    if (output.field == AxisField::RELATIVE_BASES && (output.value.numerator < 0 || output.value.numerator > 7)) return axisArgument();
    return Core::Ok();
}

bool axisView(char* output, std::size_t capacity, std::size_t& used, const AxisView& view, bool prepare) {
    const auto& c = view.configuration;
    if (!append(output, capacity, used, ",\"bus_traffic\":false,\"motion_command\":false,\"wire_motion\":\"not_requested\",\"polarity_known\":%s,\"configuration_generation\":%lu,\"target\":%lu,\"address\":%u,\"binding_generation\":%lu",
        view.commandPolarityKnown ? "true" : "false",
        static_cast<unsigned long>(c.generation), static_cast<unsigned long>(c.target.id), c.target.address, static_cast<unsigned long>(c.target.generation))) return false;
    if (prepare) {
        const auto& p = view.prepared;
        if (!append(output, capacity, used, ",\"requested\":{\"numerator\":%lld,\"denominator\":%llu,\"unit\":\"%s\",\"frame\":%u,\"relative\":%s,\"wrapped\":%s,\"angle_path\":%u,\"half_turn_tie\":%u,\"basis\":%u,\"rounding\":%u},\"requested_native\":",
            static_cast<long long>(p.requested.value.numerator), static_cast<unsigned long long>(p.requested.value.denominator), unitName(p.requested.unit), static_cast<unsigned>(p.requested.frame), p.requested.relative ? "true" : "false", p.requested.wrapped ? "true" : "false", static_cast<unsigned>(p.requested.path), static_cast<unsigned>(p.requested.tie), static_cast<unsigned>(p.requested.basis), static_cast<unsigned>(p.requested.rounding))) return false;
        if (p.exactArithmetic) {
            if (!append(output, capacity, used, "{\"integral\":%lld,\"numerator\":%llu,\"denominator\":%llu,\"negative\":%s},\"requested_native_approximate\":null",
                static_cast<long long>(p.requestedNative.integral), static_cast<unsigned long long>(p.requestedNative.numerator), static_cast<unsigned long long>(p.requestedNative.denominator), p.requestedNative.negative ? "true" : "false")) return false;
        } else if (!append(output, capacity, used, "null,\"requested_native_approximate\":%.17g", p.approximateRequestedNative)) return false;
        return append(output, capacity, used, ",\"effective_native\":%lld,\"endpoint_known\":%s,\"endpoint_native\":%lld,\"displacement_known\":%s,\"displacement_native\":%lld,\"zero_displacement\":%s,\"rounding_error\":%.17g,\"approximation_error_bound\":%.17g,\"exact_arithmetic\":%s}",
            static_cast<long long>(p.effectiveNative), p.endpointKnown ? "true" : "false", static_cast<long long>(p.endpointNative), p.displacementKnown ? "true" : "false", static_cast<long long>(p.displacementNative), p.zeroDisplacement ? "true" : "false", p.roundingError, p.approximationErrorBound, p.exactArithmetic ? "true" : "false");
    }
    if (!append(output, capacity, used, ",\"operator_scales\":[")) return false;
    const Core::UnitScale scales[] = {c.units.commandStepsPerMotorTurn, c.units.motorTurnsPerLoadTurn, c.units.fullStepsPerMotorTurn, c.units.millimetresPerLoadTurn, c.units.encoder.countsPerUnit};
    for (unsigned i = 0; i < 5; ++i) if (!append(output, capacity, used, "%s{\"numerator\":%lu,\"denominator\":%lu,\"source\":%u}", i ? "," : "", static_cast<unsigned long>(scales[i].numerator), static_cast<unsigned long>(scales[i].denominator), static_cast<unsigned>(scales[i].source))) return false;
    return append(output, capacity, used, "],\"encoder_id\":%lu,\"encoder_basis\":%u,\"encoder_polarity\":%d,\"polarity\":%d,\"position_unit\":\"%s\",\"velocity_unit\":{\"position\":\"%s\",\"time\":%u},\"acceleration_unit\":{\"position\":\"%s\",\"velocity_time\":%u,\"acceleration_time\":%u},\"relative_bases\":%u,\"native_limits\":[%lld,%lld],\"soft_limits_known\":%s,\"soft_limits\":[%lld,%lld],\"origin_known\":%s,\"origin_native\":%lld,\"origin_source\":%u,\"encoder_origin_known\":%s,\"encoder_origin_native\":%lld,\"encoder_origin_source\":%u}",
        static_cast<unsigned long>(c.units.encoder.sourceId), static_cast<unsigned>(c.units.encoder.basis), c.units.encoder.polarity, c.units.commandPolarity, unitName(c.units.settings.position), unitName(c.units.settings.velocity.position), static_cast<unsigned>(c.units.settings.velocity.time), unitName(c.units.settings.acceleration.position), static_cast<unsigned>(c.units.settings.acceleration.velocityTime), static_cast<unsigned>(c.units.settings.acceleration.accelerationTime), c.supportedRelativeBases, static_cast<long long>(c.nativeMinimum), static_cast<long long>(c.nativeMaximum), c.softLimitsKnown ? "true" : "false", static_cast<long long>(c.softMinimum), static_cast<long long>(c.softMaximum), c.originKnown ? "true" : "false", static_cast<long long>(c.originNative), static_cast<unsigned>(c.originSource), c.encoderOriginKnown ? "true" : "false", static_cast<long long>(c.encoderOriginNative), static_cast<unsigned>(c.encoderOriginSource));
}

bool stateCache(char* output, std::size_t capacity, std::size_t& used, const Snapshot& snapshot) {
    MotorControlRS::ReadTarget target; target.id = snapshot.address; target.address = snapshot.address; target.generation = snapshot.bindingGeneration;
    if (!append(output, capacity, used, ",\"now_us\":%llu,\"monitoring\":\"%s\",\"atomic_snapshot\":false,\"sample_time\":\"drive_internal_age_undocumented\",\"state_blocks\":[",
        static_cast<unsigned long long>(snapshot.nowUs), snapshot.monitorState.settings.enabled ? "enabled" : "disabled")) return false;
    for (uint8_t i = 0; i < Ess::STATE_BLOCK_COUNT; ++i) {
        const StateCache::Block* b = snapshot.stateCache ? &snapshot.stateCache->blocks[i] : nullptr;
        const bool valid = b && b->valid;
        const bool same = b && current(*b, target);
        const bool recent = b && fresh(*b, target, snapshot.nowUs, static_cast<uint64_t>(snapshot.staleAfterMs) * 1000);
        const uint32_t configuration = valid && b->value.target.id == snapshot.cachedConfigAddress &&
            b->value.target.address == snapshot.cachedConfigAddress &&
            b->value.target.generation == snapshot.cachedConfigGeneration ? snapshot.cachedConfigId : 0;
        if (!append(output, capacity, used,
            "%s{\"block\":%u,\"valid\":%s,\"current\":%s,\"fresh\":%s,\"source\":\"%s\",\"target\":%lu,\"address\":%u,\"generation\":%lu,\"operation_id\":%lu,\"attempt_known\":%s,\"last_attempt_ok\":%s,\"last_attempt_us\":%llu,\"last_attempt_target\":%lu,\"last_attempt_address\":%u,\"last_attempt_generation\":%lu,\"last_attempt_operation_id\":%lu,\"last_attempt_status\":\"%s\",\"last_attempt_detail\":%ld,\"last_success_us\":%llu,\"observed_earliest_us\":%llu,\"observed_latest_us\":%llu,\"delivered_us\":%llu,\"age_us\":",
            i ? "," : "", i, valid ? "true" : "false", same ? "true" : "false", recent ? "true" : "false", valid ? "checked_rtu_register" : "absent",
            static_cast<unsigned long>(valid ? b->value.target.id : 0), valid ? b->value.target.address : 0, static_cast<unsigned long>(valid ? b->value.target.generation : 0),
            static_cast<unsigned long>(valid ? b->value.operationId : 0), b && b->attemptKnown ? "true" : "false", b && b->lastAttemptOk ? "true" : "false",
            static_cast<unsigned long long>(b ? b->lastAttemptUs : 0), static_cast<unsigned long>(b ? b->lastAttemptTarget.id : 0), b ? b->lastAttemptTarget.address : 0,
            static_cast<unsigned long>(b ? b->lastAttemptTarget.generation : 0), static_cast<unsigned long>(b ? b->lastAttemptOperationId : 0),
            b ? MotorControlRS::errToString(b->lastAttemptStatus.code) : "OK", static_cast<long>(b ? b->lastAttemptStatus.detail : 0),
            static_cast<unsigned long long>(valid ? b->lastSuccessUs : 0), static_cast<unsigned long long>(valid ? b->observedEarliestUs : 0),
            static_cast<unsigned long long>(valid ? b->observedLatestUs : 0), static_cast<unsigned long long>(valid ? b->deliveredUs : 0))) return false;
        if (valid && snapshot.nowUs >= b->observedEarliestUs) {
            if (!append(output, capacity, used, "%llu", static_cast<unsigned long long>(ageUs(*b, snapshot.nowUs)))) return false;
        } else if (!append(output, capacity, used, "null")) return false;
        if (!append(output, capacity, used, ",\"invalidated_us\":%llu", static_cast<unsigned long long>(b ? b->invalidatedUs : 0))) return false;
        if (i == static_cast<uint8_t>(Ess::StateBlock::FEEDBACK) &&
            !append(output, capacity, used, ",\"current_config_operation_id\":%lu,\"interpretation_current\":%s",
                static_cast<unsigned long>(configuration),
                valid && b->value.configOperationId && b->value.configOperationId == configuration ? "true" : "false")) return false;
        if (!append(output, capacity, used, ",\"value\":")) return false;
        if (valid) { if (!stateValue(output, capacity, used, b->value)) return false; }
        else if (!append(output, capacity, used, "null")) return false;
        if (!append(output, capacity, used, "}")) return false;
    }
    if (!append(output, capacity, used, "],\"selected_target\":%lu,\"selected_address\":%u,\"selected_generation\":%lu,\"communication_known\":%s,\"communication_target\":%lu,\"communication_address\":%u,\"communication_generation\":%lu,\"communication_earliest_us\":%llu,\"communication_latest_us\":%llu", static_cast<unsigned long>(target.id), target.address, static_cast<unsigned long>(target.generation), snapshot.communicationKnown ? "true" : "false", static_cast<unsigned long>(snapshot.communicationTarget.id), snapshot.communicationTarget.address, static_cast<unsigned long>(snapshot.communicationTarget.generation), static_cast<unsigned long long>(snapshot.communicationEarliestUs), static_cast<unsigned long long>(snapshot.communicationLatestUs))) return false;
    if (!append(output, capacity, used, ",\"age_source\":\"model_probe\",\"communication_age_us\":")) return false;
    if (snapshot.communicationKnown && snapshot.nowUs >= snapshot.communicationEarliestUs)
        return append(output, capacity, used, "%llu", static_cast<unsigned long long>(snapshot.nowUs - snapshot.communicationEarliestUs));
    return append(output, capacity, used, "null");
}

const Entry* find(const char* name) {
    for (const Entry& entry : COMMANDS) if (std::strcmp(name, entry.name) == 0) return &entry;
    return nullptr;
}

const char* helpGroup(Command command) {
    switch(command) {
    case Command::HELP: case Command::VERSION: case Command::CAPS: case Command::PROFILE:
        return "Getting started";
    case Command::SETTINGS: case Command::READ: case Command::READ_IDENTITY: case Command::READ_CONFIG: case Command::READ_STATE:
    case Command::READ_EXCEPTION: case Command::TL57: case Command::LC57: case Command::PROBE: case Command::STATUS: case Command::HEALTH: case Command::MONITOR:
        return "Read and observe";
    case Command::MOVE_BY: case Command::MOVE_TO: case Command::MOTION: case Command::SPEED: case Command::ACCEL: case Command::DECEL:
    case Command::MOVE: case Command::POSITION: case Command::VELOCITY: case Command::HOME: case Command::ENABLE:
    case Command::MOTOR_RELEASE: case Command::ALARM_CLEAR: case Command::POSITION_CLEAR: case Command::STOP: case Command::GROUP:
    case Command::ARM: case Command::DISARM:
        return "Motor operations";
    case Command::SUBDIVISION: case Command::DRIVER: case Command::IO: case Command::SEGMENT: case Command::CONTROL: case Command::TUNING:
    case Command::MOTION_PROFILE: case Command::TARGET_PAIR: case Command::PERSISTENCE:
        return "Drive settings";
    case Command::STEPS_PER_TURN: case Command::CONFIG: case Command::HOST: case Command::USEADDR: case Command::WIRING:
    case Command::COMMUNICATION: case Command::DISCOVER: case Command::AXIS: case Command::PREPARE:
        return "Host and setup";
    case Command::RESULT: case Command::CANCEL: case Command::RELEASE:
        return "Operation results";
    default: return "Diagnostics";
    }
}
const char* helpExample(Command command, const Host& host) {
    switch(command) {
    case Command::HELP: return "help moveby\n  @1 status  (machine-readable JSON)";
    case Command::MOVE_BY: return "moveby 100\n  moveby 36 deg";
    case Command::MOVE_TO: return "moveto 100 steps\n  moveto 36 deg";
    case Command::POSITION: return "position interrupt 17  (active native move operation ID)\n  position limits\n  position limits set 2000 133334 100 case hw14\n  position limits default";
    case Command::SPEED: return "speed 60";
    case Command::ACCEL: return "accel 100";
    case Command::DECEL: return "decel 100";
    case Command::MOTION: return "motion\n  motion write\n  motion stored";
    case Command::SUBDIVISION: return "subdivision\n  subdivision options\n  subdivision 1600";
    case Command::STEPS_PER_TURN: return "stepsperturn 1000  (only if this is your established scale)";
    case Command::TL57: return "tl57 probe 1\n  tl57 read state 1\n  tl57 read config 1";
    case Command::LC57: return "lc57 probe 1";
    case Command::PROBE: return "probe 1";
    case Command::READ: return host.startExceptionRead ? "read config 1\n  read state 1\n  read exception 3 1" : "read config 1\n  read state 1";
    case Command::DEBUG: return "debug decoded\n  debug off";
    case Command::MOVE: return "move relative 100 steps native 60 configured 1";
    case Command::STOP: return "stop normal 1\n  stop fast 1";
    case Command::GROUP: return "group set 1 2 4\n  group read state\n  group move relative 200 steps native 60 configured on-failure stop fast\n  group stop fast";
    case Command::RESULT: return "result 12";
    case Command::RELEASE: return "release 12  (after inspecting the terminal result)";
    case Command::CANCEL: return "cancel 12  (local cancellation; use stop for the motor)";
    case Command::HOST: return "host\n  host caps";
    case Command::DISCOVER: return "discover addresses 1 1\n  discover inspect";
    case Command::MOTION_PROFILE:
        if (host.stageProfile) return "motion-profile read\n  motion-profile stage 50 50 60 0 100 0 1\n  result ID\n  release ID";
        if (!host.motionProfile) return "motion-profile start-speed 30";
        return host.startDriver && host.snapshot ?
            "motion-profile read\n  motion-profile inspect\n  motion-profile start-speed 30" :
            "motion-profile read\n  motion-profile inspect";
    case Command::MONITOR: return "monitor 500 10\n  monitor off";
    case Command::BENCH: return "bench\n  bench on mosfet1 200\n  bench off\n  bench clear";
    case Command::ARM: return "arm position x3 relative 1000 60\n  arm trigger 12 mosfet2 200\n  arm inspect 12\n  disarm 12";
    case Command::DISARM: return "disarm 12  (no stop; use stop for the motor)";
    case Command::PROFILE: return "profile list";
    case Command::AXIS: return "axis config";
    case Command::PREPARE: return "prepare relative 100 steps native actual";
    case Command::HOME:
        return host.qualification ? "home methods\n  home qualification install 35 60 30 100 mechanics rates ramp zero-offset auxiliary inputs" : "home methods";
    case Command::VELOCITY:
        return host.qualification ? "velocity read\n  velocity qualification install rpm ramp inputs" : nullptr;
    case Command::POSITION_CLEAR:
        return host.qualification ? "position-clear qualification install clear-semantics" : nullptr;
    case Command::IO:
        return host.ioQualification ? "io read 1\n  io qualification inspect 1 x0 assign" : "io read 1";
    default: return nullptr;
    }
}
struct HelpText {
    const char* syntax;
    const char* description;
    const char* effect;
    bool bus;
};
// A family can expose parameter reads independently of motion. Keep detailed
// help, the human menu and error usage consistent with those actual callbacks.
HelpText helpText(const Entry& entry, const Host& host) {
    HelpText text{entry.syntax, entry.description, entry.effect, entry.bus};
    const bool reads = host.startTypedRead && host.snapshot;
    if (entry.command == Command::HOME) {
        const bool motion = host.startHome && host.snapshot && host.axis;
        const bool setter = host.startDriver && host.snapshot;
        text.bus = reads || motion;
        if (reads && !motion) {
            text.syntax = "home methods | home read [address]";
            text.description = "Read raw homing parameters or list methods.";
            text.effect = "checked_parameter_read_and_method_inventory";
        } else if (motion && !reads) {
            text.syntax = "home methods | home method search_native return_native ramp_native zero|OFFSET [address]";
            text.description = "List homing methods or request qualified homing.";
            text.effect = "qualified_homing_with_fresh_completion_and_zero_evidence";
        } else if (!reads && !motion) {
            text.syntax = "home methods";
            text.description = "List documented homing methods.";
            text.effect = "local_method_inventory";
        }
        if (setter) {
            text.bus = true;
            text.syntax = reads && motion ? entry.syntax : reads ? "home methods | home read [address] | home auxiliary <0..11>" :
                motion ? "home methods | home auxiliary <0..11> | home method search_native return_native ramp_native zero|OFFSET [address]" :
                "home methods | home auxiliary <0..11>";
            text.description = reads && motion ? entry.description : reads ? "Read homing parameters, select auxiliary configuration or list methods." :
                motion ? "Select auxiliary configuration, list methods or request qualified homing." :
                "Select auxiliary configuration or list methods.";
            text.effect = "explicit_auxiliary_setting_with_independent_active_policy";
        } else if (reads && motion) {
            text.syntax = "home methods | home read [address] | home method search_native return_native ramp_native zero|OFFSET [address]";
            text.description = "Read native homing parameters, list methods or request qualified homing.";
            text.effect = "checked_parameter_read_or_qualified_homing";
        }
        if (host.inspectHomeQualification && reads && motion && setter)
            text.syntax = "home methods | home qualification | home read [address] | home auxiliary <0..11> | home method search_native return_native ramp_native zero|OFFSET [address]";
        if (host.qualification && host.inspectHomeQualification && reads && motion && setter) {
            text.syntax = "home methods | home qualification | home qualification install METHOD SEARCH RETURN RAMP mechanics rates ramp zero-offset auxiliary inputs [index] [reference] [offset] [soft-limits] | home qualification revoke | home read [address] | home restore SNAPSHOT_ID|inspect | home auxiliary <0..11> | home method search_native return_native ramp_native zero|OFFSET [address]";
            text.description = "Read parameters, select auxiliary, list methods or home. Install requires zero-offset even with offset. soft-limits requires reference.";
        }
    } else if (entry.command == Command::VELOCITY) {
        const bool motion = host.startVelocity && host.snapshot && host.axis;
        text.bus = reads || motion;
        if (reads && !motion) {
            text.syntax = "velocity read [address]";
            text.description = "Read raw velocity parameters.";
            text.effect = "checked_parameter_read";
        } else if (motion && !reads) {
            text.syntax = "velocity value rpm|steps/s|fullsteps/s|counts/s|turns/s|deg/s|rad/s|mm/s native|motor|load duration_ms configured|accel acc dec rpm/s|unit/s2 normal|fast [round mode error [approx error]] [ramp-round mode] [address]";
            text.description = "Request finite velocity with an explicit stop policy.";
            text.effect = "finite_serial_velocity_with_explicit_stop";
        } else if (reads && motion && host.qualification) {
            text.syntax = "velocity read [address] | velocity qualification install rpm ramp inputs [negative] [ramp-time] | velocity qualification revoke | velocity value rpm|steps/s|fullsteps/s|counts/s|turns/s|deg/s|rad/s|mm/s native|motor|load duration_ms configured|accel acc dec rpm/s|unit/s2 normal|fast [round mode error [approx error]] [ramp-round mode] [address]";
            text.description = "Read native velocity parameters, state qualification facts or request finite velocity with an explicit stop policy.";
        }
    } else if (entry.command == Command::POSITION_CLEAR) {
        if (host.qualification) {
            text.syntax = "position-clear [address] | position-clear qualification | position-clear qualification install clear-semantics | position-clear qualification revoke";
            text.description = "Explicitly set the drive position counter to zero, after stating that its clear semantics are qualified.";
        }
    } else if (entry.command == Command::MOTION_PROFILE) {
        const bool setter = host.startDriver && host.snapshot;
        if (!setter) {
            text.syntax = "motion-profile read|inspect|restore|forget";
            text.description = "Read, inspect or restore position parameters; forget releases the snapshot.";
            text.effect = "snapshot_position_parameters_restore_or_explicitly_release_snapshot";
        } else if (!host.motionProfile) {
            text.syntax = "motion-profile start-speed <native>";
            text.description = "Explicitly set the native position start-speed word.";
            text.effect = "explicit_native_start_speed_setting";
        } else if (host.qualification) {
            text.syntax = "motion-profile read|inspect|restore|forget | motion-profile stage ACC DEC RPM TARGET_W0 TARGET_W1 ORDER ADDRESS [model firmware] | motion-profile start-speed <native> | motion-profile start-speed relation RAW_WORD MIN_RPM [ADDRESS BINDING CONFIG SERIAL]";
            text.description = "Read, inspect or restore position parameters. After a possible change, supply an independently qualified minimum rpm for the stored word. Optional address and generations must match the selected drive.";
        }
    } else if (entry.command == Command::IO && host.ioQualification) {
        text.syntax = "io read [address] | io set FIELD VALUE [FIELD VALUE ...] [address] | io qualification install [member] ADDRESS xN FUNCTION POLARITY PURPOSE MAPPING [triggers-inhibited] [protection-removal] | io qualification install ADDRESS yN FUNCTION POLARITY CUSTOM assign MAPPING LOAD LEVELS | io qualification inspect [member] ADDRESS TERMINAL PURPOSE | io qualification revoke [member] ADDRESS TERMINAL PURPOSE";
        text.description = "Read or update I/O settings, or state exact terminal facts. Purposes: assign, configure, finite-move, segment; member supports finite-move. Mapping: unknown, before, after; load: none, indicator, control; levels: inactive, active, either. Qualification is local.";
        text.bus = host.startDriver && host.snapshot;
        if (!text.bus) text.syntax = "io qualification install [member] ADDRESS xN FUNCTION POLARITY PURPOSE MAPPING [triggers-inhibited] [protection-removal] | io qualification install ADDRESS yN FUNCTION POLARITY CUSTOM assign MAPPING LOAD LEVELS | io qualification inspect [member] ADDRESS TERMINAL PURPOSE | io qualification revoke [member] ADDRESS TERMINAL PURPOSE";
    } else if (entry.command == Command::READ && host.startExceptionRead) {
        text.syntax = host.startTypedRead ? "read identity|config|state [address] | read exception 3|5|6 [address]" : EXCEPTION_ENTRY.syntax;
        text.description = host.startTypedRead ?
            "Refresh drive identity, configuration or state through checked reads, or send one documented FC03 exception example." :
            EXCEPTION_ENTRY.description;
    } else if (entry.command == Command::STATS) {
        if (!host.snapshot) text.syntax = "stats reset";
        else if (!host.resetStats) text.syntax = "stats";
    }
    return text;
}
bool helpEffect(char* output,std::size_t capacity,std::size_t& used,const char* effect) {
    for (const char* p=effect;*p;++p) {
        if (used+1>=capacity) return false;
        output[used++]=*p=='_'?' ':*p;
    }
    output[used]='\0';
    return true;
}

const char* motorKind(Core::ActionKind kind) {
    switch (kind) { case Core::ActionKind::ENABLE: return "enable";
    case Core::ActionKind::RELEASE: return "release"; case Core::ActionKind::CLEAR_ALARM: return "clear_alarm";
    case Core::ActionKind::STOP: return "stop"; case Core::ActionKind::CLEAR_POSITION: return "clear_position"; } return "unknown";
}
const char* motorCommand(Core::ActionKind kind) {
    return kind == Core::ActionKind::CLEAR_POSITION ? "position-clear" : kind == Core::ActionKind::RELEASE ? "motor-release" : kind == Core::ActionKind::CLEAR_ALARM ? "alarm-clear" : motorKind(kind);
}
const char* stopPolicy(const Core::ActionRequest& request) {
    return request.kind != Core::ActionKind::STOP ? "null" : request.stop.behavior == Core::StopBehavior::CONFIGURED_DECELERATION ? "\"normal\"" : "\"fast\"";
}

bool moveRelation(char* output, std::size_t capacity, std::size_t& used, const MoveRelation& relation) {
    return append(output, capacity, used,
        ",\"relation\":{\"original_operation_id\":%lu,\"replacement_operation_id\":%lu,\"observation_superseded\":%s}",
        static_cast<unsigned long>(relation.originalOperationId), static_cast<unsigned long>(relation.replacementOperationId),
        boolean(relation.observationSuperseded));
}
bool actionEvidence(char* output, std::size_t capacity, std::size_t& used, const Ess::ActionEvidence& evidence) {
    char raw[Ess::ACTION_MAX_REPLY_BYTES * 2 + 1]; hex(evidence.raw, evidence.length, raw, sizeof(raw));
    return append(output, capacity, used,
        "{\"step\":%u,\"event\":%u,\"raw_hex\":\"%s\",\"received_length\":%u,\"tx_accepted\":%u,\"tx_complete\":%s,\"response_confirmed\":%s,\"qualified\":%s,\"execution_unknown\":%s,\"earliest_us\":%llu,\"latest_us\":%llu,\"delivered_us\":%llu,\"transport_detail\":%ld,\"status\":\"%s\",\"detail\":%ld,\"frame_error\":%u}",
        evidence.step, static_cast<unsigned>(evidence.event), raw, static_cast<unsigned>(evidence.receivedLength), static_cast<unsigned>(evidence.txAccepted),
        boolean(evidence.txComplete), boolean(evidence.responseConfirmed), boolean(evidence.qualified), boolean(evidence.executionUnknown),
        static_cast<unsigned long long>(evidence.earliestUs), static_cast<unsigned long long>(evidence.latestUs), static_cast<unsigned long long>(evidence.deliveredUs),
        static_cast<long>(evidence.transportDetail), Core::errToString(evidence.status.code), static_cast<long>(evidence.status.detail), static_cast<unsigned>(evidence.frameError));
}
const char* recoveryOutcomeName(Rtu::RecoveryOutcome outcome) {
    switch (outcome) {
    case Rtu::RecoveryOutcome::RECOVERED: return "recovered";
    case Rtu::RecoveryOutcome::EXPIRED: return "expired";
    case Rtu::RecoveryOutcome::READ_ERROR: return "read_error";
    case Rtu::RecoveryOutcome::TRANSPORT_ERROR: return "transport_error";
    }
    return "expired";
}
bool stopRecoveryEvidence(char* output, std::size_t capacity, std::size_t& used, const ResultView* view) {
    if (!view || !view->stopRecoveryOperationId) return true;
    if (!append(output, capacity, used, ",\"stop_recovery\":{\"operation_id\":%lu,\"pending\":%s,\"result\":",
        static_cast<unsigned long>(view->stopRecoveryOperationId), boolean(!view->stopRecovery))) return false;
    if (view->stopRecovery) {
        const auto& r = *view->stopRecovery;
        if (!append(output, capacity, used,
            "{\"id\":%llu,\"ok\":%s,\"outcome\":\"%s\",\"transport\":\"%s\",\"requested_us\":%llu,\"deadline_us\":%llu,\"finished_us\":%llu,\"interrupted_slot\":%u,\"interrupted_generation\":%llu}",
            static_cast<unsigned long long>(r.id), boolean(r.outcome == Rtu::RecoveryOutcome::RECOVERED),
            recoveryOutcomeName(r.outcome), Rtu::reasonName(r.reason),
            static_cast<unsigned long long>(r.requestedUs), static_cast<unsigned long long>(r.deadlineUs),
            static_cast<unsigned long long>(r.finishedUs), static_cast<unsigned>(r.interrupted.slot),
            static_cast<unsigned long long>(r.interrupted.generation))) return false;
    } else if (!append(output, capacity, used, "null")) return false;
    if (!append(output, capacity, used, ",\"before_attempt\":")) return false;
    if (view->stopBeforeRecovery) {
        const auto& c = *view->stopBeforeRecovery;
        const auto& t = c.transport;
        // The reply bytes are hex-encoded straight into the output (no stack copy).
        const std::size_t shown = t.rxLength < Rtu::MAX_FRAME ? t.rxLength : Rtu::MAX_FRAME;
        if (!append(output, capacity, used,
            "{\"request_slot\":%u,\"request_generation\":%llu,\"target\":%lu,\"generation\":%lu,\"address\":%u,\"function\":%u,\"register\":%u,\"value\":%u,\"admitted_us\":%llu,\"deadline_us\":%llu,\"dispatch_deadline_us\":%llu,\"outcome\":%u,\"cancellation\":%u,\"transport\":\"%s\",\"tx_accepted\":%u,\"tx_complete\":%s,\"raw_hex\":\"",
            static_cast<unsigned>(c.id.slot), static_cast<unsigned long long>(c.id.generation),
            static_cast<unsigned long>(c.expected.target), static_cast<unsigned long>(c.expected.targetGeneration),
            c.expected.address, c.expected.function, c.expected.first, c.expected.value,
            static_cast<unsigned long long>(c.admittedUs), static_cast<unsigned long long>(c.deadlineUs),
            static_cast<unsigned long long>(c.dispatchDeadlineUs), static_cast<unsigned>(c.outcome), static_cast<unsigned>(c.cancellation),
            Rtu::reasonName(t.reason), t.txAccepted, boolean(t.txComplete)) ||
            !appendHex(output, capacity, used, c.raw, shown) ||
            !append(output, capacity, used,
            "\",\"received_length\":%u,\"rx_truncated\":%s,\"execution_unknown\":%s,\"started_us\":%llu,\"ended_us\":%llu,\"qualified\":%s,\"earliest_us\":%llu,\"latest_us\":%llu,\"status\":\"%s\",\"detail\":%ld}",
            t.rxLength, boolean(t.rxTruncated), boolean(c.executionUnknown),
            static_cast<unsigned long long>(t.startedUs), static_cast<unsigned long long>(t.endedUs), boolean(t.closureQualified),
            static_cast<unsigned long long>(t.closureEarliestUs), static_cast<unsigned long long>(t.closureLatestUs),
            Core::errToString(c.validation.code), static_cast<long>(c.validation.detail))) return false;
    } else if (!append(output, capacity, used, "null")) return false;
    return append(output, capacity, used, "}");
}
const char* actionName(Action value) {
    switch (value) {
    case Action::OK: return "accepted";
    case Action::BUSY: return "busy";
    case Action::RECOVERY_REQUIRED: return "recovery_required";
    case Action::UNAVAILABLE: return "unavailable";
    case Action::FAILED: return "failed";
    case Action::QUEUE_FULL: return "queue_full";
    case Action::RESULTS_FULL: return "results_full";
    case Action::IDS_EXHAUSTED: return "ids_exhausted";
    case Action::INVALID: return "invalid";
    case Action::ALREADY_TERMINAL: return "already_terminal";
    case Action::TIMING_UNQUALIFIED: return "timing_unqualified";
    case Action::UNSUPPORTED: return "unsupported";
    case Action::AXIS_CONFLICT: return "axis_conflict";
    case Action::UNRESOLVED: return "unresolved";
    case Action::UNIMPLEMENTED: return "unimplemented";
    case Action::QUALIFICATION_REQUIRED: return "qualification_required";
    case Action::REFERENCE_NOT_READY: return "reference_not_ready";
    case Action::OPERATING_LIMIT: return "operating_limit";
    case Action::TARGET_RANGE: return "target_range";
    case Action::ORIGINAL_STOPPED: return "original_stopped";
    }
    return "failed";
}

const char* groupKindName(GroupOperationKind kind) {
    switch (kind) {
    case GroupOperationKind::SET: return "set";
    case GroupOperationKind::MOVE: return "move";
    case GroupOperationKind::STOP: return "stop";
    case GroupOperationKind::READ_STATE: return "read_state";
    }
    return "unknown";
}
const char* groupCommandName(GroupOperationKind kind) {
    switch (kind) {
    case GroupOperationKind::SET: return "group-set";
    case GroupOperationKind::MOVE: return "group-move";
    case GroupOperationKind::STOP: return "group-stop";
    case GroupOperationKind::READ_STATE: return "group-read-state";
    }
    return "group";
}
const char* groupStartName(GroupStart start) {
    switch (start) {
    case GroupStart::NOT_SENT: return "not_sent";
    case GroupStart::STARTED: return "started";
    case GroupStart::UNKNOWN: return "unknown";
    case GroupStart::REJECTED: return "rejected";
    }
    return "unknown";
}
const char* groupJoinName(GroupJoin join) {
    switch (join) {
    case GroupJoin::NOT_READ: return "not_read";
    case GroupJoin::JOINED: return "joined";
    case GroupJoin::ABSENT: return "absent";
    case GroupJoin::UNEXPECTED: return "unexpected";
    }
    return "unknown";
}
const char* groupPolicyName(GroupFailurePolicy policy) {
    switch (policy) {
    case GroupFailurePolicy::NONE: return "none";
    case GroupFailurePolicy::STOP_NORMAL: return "stop_normal";
    case GroupFailurePolicy::STOP_FAST: return "stop_fast";
    case GroupFailurePolicy::LEAVE: return "leave";
    }
    return "unknown";
}
const char* stageReadbackName(GroupStageReadback readback) {
    switch (readback) {
    case GroupStageReadback::NOT_READ: return "not_read";
    case GroupStageReadback::MATCH: return "match";
    case GroupStageReadback::MISMATCH: return "mismatch";
    }
    return "unknown";
}
const char* actionStateName(Core::ActionState state) {
    switch (state) {
    case Core::ActionState::EMPTY: return "empty";
    case Core::ActionState::ACTIVE: return "active";
    case Core::ActionState::SUCCEEDED: return "succeeded";
    case Core::ActionState::FAILED: return "failed";
    }
    return "unknown";
}
const char* memberAdmission(uint32_t operationId, Action admission) {
    return operationId ? "admitted" : admission == Action::OK ? "not_attempted" : actionName(admission);
}
} // namespace

const char* outcomeName(Rtu::Outcome value) {
    switch (value) {
    case Rtu::Outcome::QUEUE_EXPIRED: return "queue_expired";
    case Rtu::Outcome::TRANSPORT: return "transport";
    case Rtu::Outcome::SUCCESS: return "success";
    case Rtu::Outcome::DEVICE_REJECTED: return "device_rejected";
    case Rtu::Outcome::CHECKED_EXCEPTION: return "checked_exception";
    case Rtu::Outcome::INVALID_REPLY: return "invalid_reply";
    case Rtu::Outcome::CANCELLED: return "cancelled";
    case Rtu::Outcome::DISPATCH_EXPIRED: return "dispatch_expired";
    case Rtu::Outcome::SENT: return "sent";
    }
    return "unknown";
}
const char* cancellationName(Rtu::Cancellation value) {
    switch (value) {
    case Rtu::Cancellation::NONE: return "none";
    case Rtu::Cancellation::REQUEST: return "request";
    case Rtu::Cancellation::GENERATION: return "generation";
    case Rtu::Cancellation::RECOVERY: return "recovery";
    }
    return "unknown";
}

bool Console::welcome() noexcept {
    if (outputPending()) return false;
    const Format saved=outputFormat_;
    outputFormat_=Format::HUMAN;
    std::snprintf(output_,sizeof(output_),
        "MotorControl-RS %s\nType help for commands; help COMMAND shows usage.\nPlain commands use human output. Prefix @ID for JSON, for example @1 status.",Core::VERSION);
    emit(0,true);
    outputFormat_=saved;
    return true;
}

bool Console::outstanding(uint32_t id) const noexcept {
    for (const auto& reply : stopReplies_) if (reply.pending && reply.id == id) return true;
    for (const auto& item : outstanding_) if (item.commandId == id) return true;
    return false;
}
bool Console::humanResult(uint32_t operationId) const noexcept {
    for (const auto& item : outstanding_)
        if (item.operationId == operationId) return item.format == Format::HUMAN;
    return false;
}
std::size_t Console::availableSlot(bool stop, bool groupStop, bool lcStop, bool tlStop) const noexcept {
    // Nine ordinary correlations, four ordinary stop slots, then two group stops.
    const std::size_t begin = tlStop ? TL57_STOP_FIRST : lcStop ? LC57_STOP_FIRST : groupStop ? OUTSTANDING_CAPACITY + 3 : stop ? OUTSTANDING_CAPACITY - 1 : 0;
    const std::size_t end = tlStop ? OUTSTANDING_SLOTS : lcStop ? TL57_STOP_FIRST : groupStop ? LC57_STOP_FIRST : stop ? OUTSTANDING_CAPACITY + 3 : OUTSTANDING_CAPACITY - 1;
    for (std::size_t i = begin; i < end; ++i)
        if (!outstanding_[i].commandId) return i;
    return OUTSTANDING_SLOTS;
}
bool Console::track(uint32_t id, uint32_t operationId, bool stop, bool groupStop, bool lcStop, bool tlStop) noexcept {
    const std::size_t slot = availableSlot(stop, groupStop, lcStop, tlStop);
    if (slot == OUTSTANDING_SLOTS) return false;
    auto& item = outstanding_[slot];
    item.commandId = id; item.operationId = operationId; item.format = outputFormat_;
    return true;
}
void Console::untrack(uint32_t operationId) noexcept {
    for (auto& item : outstanding_) if (item.operationId == operationId) item = Outstanding();
}
void Console::emit(uint32_t terminalOperation, bool humanText) noexcept {
    if (outputPending_) { ++inputDropped_; return; }
    if (outputFormat_ == Format::HUMAN && !humanText) {
        if (!renderHuman(output_, pendingOutput_, sizeof(pendingOutput_))) {
            if (terminalOperation)
                std::snprintf(pendingOutput_, sizeof(pendingOutput_),
                    "ERROR: response formatting failed. Inspect @ID result %lu for JSON evidence.",
                    static_cast<unsigned long>(terminalOperation));
            else
                std::snprintf(pendingOutput_, sizeof(pendingOutput_),
                    "ERROR: response formatting failed. Inspect retained results with @ID result N; do not repeat writes.");
        }
    } else std::memcpy(pendingOutput_, output_, std::strlen(output_) + 1);
    outputPending_ = true;
    pendingTerminalOperation_ = terminalOperation;
    serviceOutput();
}
bool Console::serviceOutput() noexcept {
    if (outputPending_) {
        if (!host_.emitLine || !host_.emitLine(host_.context, pendingOutput_, std::strlen(pendingOutput_))) return false;
        outputPending_ = false;
        if (pendingTerminalOperation_) untrack(pendingTerminalOperation_);
        pendingTerminalOperation_ = 0;
    }
    if (stopReplies_[0].pending) {
        const StopReply reply = stopReplies_[0];
        for (std::size_t i = 0; i + 1 < STOP_REPLY_STORAGE; ++i) stopReplies_[i] = stopReplies_[i + 1];
        stopReplies_[STOP_REPLY_STORAGE - 1] = StopReply();
        outputFormat_ = reply.format;
        // action emits at most this one additional line. Each nested call
        // removes one retained reply, so the depth is bounded by their capacity.
        action(reply.id, reply.command, reply.result, reply.address, reply.operationId,
               reply.ordinaryStop, reply.replacedOperationId, reply.stopEscalation, reply.profile);
        return !outputPending_;
    }
    return true;
}

void Console::error(uint32_t id, const char* command, const char* reason, const char* profile) noexcept {
    if (outputFormat_ == Format::HUMAN) {
        std::size_t used=0;
        const bool fits=append(output_,sizeof(output_),used,"ERROR: %s: ",command) &&
            helpEffect(output_,sizeof(output_),used,reason) &&
            append(output_,sizeof(output_),used,".%s%s%s%s",syntax_?"\nUsage: ":"",syntax_?syntax_:"",
                helpCommand_?"\nHelp: help ":"\nType help for available commands.",helpCommand_?helpCommand_:"");
        if (!fits) std::snprintf(output_,sizeof(output_),"ERROR: command failed. Type help for usage.");
        emit(0,true); return;
    }
    std::snprintf(output_, sizeof(output_),
        "{\"type\":\"reply\",\"profile\":\"%s\",\"id\":%lu,\"command\":\"%s\",\"ok\":false,\"result\":\"%s\"}",
        profile, static_cast<unsigned long>(id), command, reason);
    emit();
}

void Console::retainStopReply(uint32_t id, const char* command, Action result, uint8_t address,
                              uint32_t operationId, bool ordinaryStop, uint32_t replacedOperationId,
                              bool stopEscalation, const char* profile) noexcept {
    // Each admitted family stop has reserved reply storage even under ordinary output pressure.
    std::size_t capacity = STOP_REPLY_CAPACITY;
    for (const auto& reply : stopReplies_)
        if (reply.pending && reply.result == Action::OK && (!std::strcmp(reply.profile, LC57_PROFILE_ID) || !std::strcmp(reply.profile, TL57_PROFILE_ID))) ++capacity;
    if (result == Action::OK && (!std::strcmp(profile, LC57_PROFILE_ID) || !std::strcmp(profile, TL57_PROFILE_ID))) ++capacity;
    std::size_t slot = 0;
    while (slot < capacity && stopReplies_[slot].pending) ++slot;
    if (slot == capacity) {
        // Keep accepted operation correlations. Excess refusals may be dropped.
        while (slot && stopReplies_[slot - 1].result == Action::OK) --slot;
        ++inputDropped_;
        if (!slot) return;
        --slot;
        // Append the new admission after older accepted replies. Their operation
        // IDs must remain ordered even when a refusal frees a queue position.
        for (std::size_t i = slot; i + 1 < capacity; ++i) stopReplies_[i] = stopReplies_[i + 1];
        slot = capacity - 1;
    }
    StopReply& reply = stopReplies_[slot];
    reply.pending = true; reply.id = id; reply.command = command;
    reply.profile = profile;
    reply.address = address; reply.result = result; reply.operationId = operationId;
    reply.ordinaryStop = ordinaryStop; reply.replacedOperationId = replacedOperationId;
    reply.stopEscalation = stopEscalation; reply.format = outputFormat_;
}

void Console::action(uint32_t id, const char* command, Action result, uint8_t address, uint32_t operationId,
                     bool ordinaryStop, uint32_t replacedOperationId, bool stopEscalation, const char* profile) noexcept {
    const char* readKind = readKindField(command);
    const bool moveForm = !std::strncmp(command, "move-", 5);
    const bool admitted = readKind || moveForm || listed(command, ADMITTED);
    std::snprintf(output_, sizeof(output_),
        "{\"type\":\"reply\",\"profile\":\"%s\",\"id\":%lu,\"command\":\"%s\",\"ok\":%s,\"result\":\"%s\",\"address\":%u,\"operation_id\":%lu%s}",
        profile, static_cast<unsigned long>(id), command, boolean(result == Action::OK),
        result == Action::OK && !admitted ? "done" : actionName(result), address,
        static_cast<unsigned long>(operationId), readKind ? readKind : "");
    if (result == Action::OK && ordinaryStop) {
        std::size_t used = std::strlen(output_) - 1;
        if (!append(output_, sizeof(output_), used, ",\"replaced_operation_id\":%lu,\"stop_escalation\":%s}",
            static_cast<unsigned long>(replacedOperationId), boolean(stopEscalation))) return;
    }
    // A full correlation table returns BUSY without calling the owner. Its
    // previous refusal belongs to an earlier command.
    const bool setting = moveForm || listed(command, SETTING_REFUSALS);
    SettingsRefusal refusal;
    if (result != Action::OK && setting && (result != Action::BUSY || availableSlot() != OUTSTANDING_SLOTS) &&
        host_.settingsRefusal && host_.settingsRefusal(host_.context, refusal) && refusal.reason &&
        (!refusal.address || refusal.address == address)) {
        std::size_t used = std::strlen(output_) - 1;
        if (!append(output_, sizeof(output_), used, ",\"reason\":\"%s\",\"purpose\":\"%s\",\"read_first\":\"%s\"",
                refusal.reason, refusal.purpose ? refusal.purpose : "configure", refusal.readFirst ? refusal.readFirst : "read config") ||
            (refusal.terminal >= 0 && refusal.terminal < 6 && !append(output_, sizeof(output_), used, ",\"terminal\":\"%c%d\"",
                refusal.terminal < 4 ? 'x' : 'y', refusal.terminal < 4 ? refusal.terminal : refusal.terminal - 4)) ||
            !append(output_, sizeof(output_), used, "}")) { error(id, command, "output_full"); return; }
    }
    emit();
}

void Console::feed(char value) noexcept {
    if (value == '\n' && afterCr_) { afterCr_ = false; return; }
    afterCr_ = value == '\r';
    if (value == '\r' || value == '\n') {
        // Select framing before errors/tokenization: even a malformed or
        // overlong correlated command must receive a machine-readable error.
        std::size_t first=0;
        while(first<length_ && (line_[first]==' ' || line_[first]=='\t')) ++first;
        outputFormat_=first<length_ && line_[first]=='@'?Format::JSON:defaultFormat_;
        line_[length_] = '\0';
        const char* command = line_ + first;
        if (*command == '@') {
            command += std::strcspn(command, " \t");
            command += std::strspn(command, " \t");
        }
        const bool lc57 = !std::strncmp(command, "lc57", 4) &&
            (command[4] == '\0' || command[4] == ' ' || command[4] == '\t');
        const bool tl57 = !std::strncmp(command, "tl57", 4) &&
            (command[4] == ' ' || command[4] == '\t');
        const char* verb = tl57 ? command + 4 + std::strspn(command + 4, " \t") : "";
        const bool positionLine = !std::strncmp(verb, "move", 4) && (verb[4] == ' ' || verb[4] == '\t');
        const bool extended = lc57 || positionLine;
        syntax_=helpCommand_=nullptr;
        if (overflow_ || (!extended && length_ >= LINE_CAPACITY)) error(0, "input", "line_too_long");
        else if (invalid_) error(0, "input", "invalid_input");
        else if (length_) dispatch(extended ? LC57_TOKEN_CAPACITY : 22);
        length_ = 0;
        overflow_ = invalid_ = false;
        return;
    }
    const unsigned char byte = static_cast<unsigned char>(value);
    if ((byte < 32 && value != '\t') || byte > 126) { invalid_ = true; return; }
    if (length_ + 1 >= sizeof(line_)) { overflow_ = true; return; }
    if (!overflow_ && !invalid_) line_[length_++] = value;
}

void Console::setReportSerial(const HostTuple* tuple, uint32_t generation) noexcept {
    reportingGeneration_ = tuple && reviewedHostTuple(*tuple) ? generation : 0;
    reportingTuple_ = tuple ? *tuple : HostTuple();
}
const char* communicationField(Ess::CommunicationField field) {
    return field == Ess::CommunicationField::ADDRESS ? "address" : field == Ess::CommunicationField::BAUD ? "baud" : "format";
}
bool communicationEndpoint(char* output, std::size_t capacity, std::size_t& used,
                           const Core::ReadTarget& target, const Core::ActiveSerialTuple& serial) {
    return append(output, capacity, used, "{\"target\":%lu,\"address\":%u,\"generation\":%lu,\"baud\":%lu,\"data_bits\":%u,\"parity\":%u,\"stop_bits\":%u,\"serial_known\":%s}",
        static_cast<unsigned long>(target.id), target.address, static_cast<unsigned long>(target.generation),
        static_cast<unsigned long>(serial.baud), serial.dataBits, static_cast<unsigned>(serial.parity), serial.stopBits, boolean(serial.known));
}
bool communicationEvidence(char* output, std::size_t capacity, std::size_t& used, const Ess::CommunicationEvidence& e) {
    return append(output, capacity, used, "{\"endpoint\":") && communicationEndpoint(output, capacity, used, e.target, e.serial) &&
        append(output, capacity, used, ",\"eligible_us\":%llu,\"deadline_us\":%llu,\"readback_known\":%s,\"readback\":%u,\"wire\":",
            static_cast<unsigned long long>(e.eligibleUs), static_cast<unsigned long long>(e.deadlineUs), boolean(e.readbackKnown), e.readback) &&
        actionEvidence(output, capacity, used, e.wire) && append(output, capacity, used, "}");
}
bool communicationContext(char* output, std::size_t capacity, std::size_t& used, const Ess::CommunicationContext* c) {
    if (!c) return append(output, capacity, used, "null");
    if (!append(output, capacity, used,
        "{\"operation_id\":%lu,\"field\":\"%s\",\"register\":%u,\"previous\":%u,\"requested\":%u,\"readback\":%u,\"readback_known\":%s,\"observed_active_known\":%s,\"activation_unknown\":%s,\"effects\":%s,\"uncertain\":%s,\"execution\":%u,\"state\":%u,\"outcome\":%u,\"write_outcome\":%u,\"step\":%u,\"confirmations\":%u,\"save\":\"%s\",\"restart\":\"%s\",\"status\":\"%s\",\"detail\":%ld,\"deadline_us\":%llu,\"before\":",
        static_cast<unsigned long>(c->operationId), communicationField(c->request.field), c->reg,c->previous,c->requested,c->readback,
        boolean(c->readbackKnown),boolean(c->observedActiveKnown),boolean(c->activationUnknown),boolean(c->effects),boolean(c->uncertain),
        static_cast<unsigned>(c->execution),static_cast<unsigned>(c->state),static_cast<unsigned>(c->outcome),static_cast<unsigned>(c->writeOutcome),c->step,c->confirmations,
        c->save==Ess::CommunicationRequirement::REQUIRED?"required":"unresolved", c->restart==Ess::CommunicationRequirement::REQUIRED?"required":"unresolved",
        Core::errToString(c->status.code),static_cast<long>(c->status.detail),static_cast<unsigned long long>(c->deadlineUs)) ||
        !communicationEndpoint(output,capacity,used,c->beforeTarget,c->beforeSerial) || !append(output,capacity,used,",\"requested_endpoint\":") ||
        !communicationEndpoint(output,capacity,used,c->requestedTarget,c->requestedSerial) || !append(output,capacity,used,",\"observed_active\":") ||
        !communicationEndpoint(output,capacity,used,c->observedActiveTarget,c->observedActiveSerial) || !append(output,capacity,used,",\"write_evidence\":") ||
        !communicationEvidence(output,capacity,used,c->writeEvidence) || !append(output,capacity,used,",\"confirmation_evidence\":[")) return false;
    for (uint8_t i=0;i<c->confirmations && i<2;++i)
        if ((i && !append(output,capacity,used,",")) || !communicationEvidence(output,capacity,used,c->confirmationEvidence[i])) return false;
    return append(output,capacity,used,"]}");
}
const char* persistenceKind(Ess::PersistenceKind kind) {
    return kind == Ess::PersistenceKind::SAVE ? "save" : "factory-restore";
}
// These snapshots are explicitly partial. Compact arrays retain the raw values
// and observation budgets without duplicating the descriptive register ledger.
bool persistenceSnapshot(char* output, std::size_t capacity, std::size_t& used,
                         const Ess::ConfigObservation& c, const Ess::IdentityObservation& i,
                         const Ess::StateObservation& s, const Core::ActiveSerialTuple& serial,
                         uint32_t generation) {
    const auto& r=c.raw;
    if (!append(output,capacity,used,"{\"endpoint\":") || !communicationEndpoint(output,capacity,used,c.target,serial) ||
        !append(output,capacity,used," ,\"configuration_generation\":%lu,\"operation_ids\":[%lu,%lu,%lu],\"config_words\":[%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u],\"identity_words\":[%u,%u,%u,%u],\"motion_words\":[%u,%u],\"provenance\":[",
            static_cast<unsigned long>(generation),static_cast<unsigned long>(c.operationId),static_cast<unsigned long>(i.operationId),static_cast<unsigned long>(s.operationId),
            r.direction,r.subdivision,r.customNode,r.baud,r.format,r.overLimitStop,r.softLimitEnable,r.wordOrder,r.inputPolarity,
            r.inputFunctions[0],r.inputFunctions[1],r.inputFunctions[2],r.inputFunctions[3],r.algorithm,r.encoderResolution,
            i.rawModel,i.rawVersion,i.rawActiveNode,i.rawDip,s.rawAlarm,s.rawMotion)) return false;
    for (uint8_t index=0; index<7; ++index) {
        const auto& p=index<5?c.provenance[index]:index==5?i.provenance:s.provenance;
        char raw[Ess::READ_MAX_REPLY_BYTES*2+1];hex(p.raw,p.length,raw,sizeof(raw));
        if ((index && !append(output,capacity,used,",")) ||
            !append(output,capacity,used,"[%u,%u,\"%s\",%llu,%llu,%llu,%llu]",p.first,p.count,raw,
                static_cast<unsigned long long>(p.attemptedUs),static_cast<unsigned long long>(p.earliestUs),
                static_cast<unsigned long long>(p.latestUs),static_cast<unsigned long long>(p.deliveredUs))) return false;
    }
    return append(output,capacity,used,"]}");
}
bool persistenceContext(char* output, std::size_t capacity, std::size_t& used, const Ess::PersistenceContext* c) {
    if (!c) return append(output,capacity,used,"null");
    if (!append(output,capacity,used,
        "{\"operation_id\":%lu,\"kind\":\"%s\",\"state\":%u,\"outcome\":%u,\"execution\":%u,\"persistence\":%u,\"status\":\"%s\",\"detail\":%ld,\"register\":%u,\"value\":%u,\"effects\":%s,\"uncertain\":%s,\"snapshot_complete\":%s,\"verification_known\":%s,\"live_readback_known\":%s,\"restart_required_for_proof\":%s,\"manual_intervention_required\":%s,\"communication_changed\":%s,\"configuration_invalidated\":%s,\"matching_fields\":%u,\"verified_fields\":%u,\"verification_count\":%u,\"started_us\":%llu,\"deadline_us\":%llu,\"backup_source\":%lu,\"complete_backup\":%s,\"before\":",
        static_cast<unsigned long>(c->operationId),persistenceKind(c->kind),static_cast<unsigned>(c->state),static_cast<unsigned>(c->outcome),
        static_cast<unsigned>(c->execution),static_cast<unsigned>(c->persistence),Core::errToString(c->status.code),static_cast<long>(c->status.detail),c->reg,c->value,
        boolean(c->effects),boolean(c->uncertain),boolean(c->configurationSnapshotComplete),boolean(c->verificationKnown),boolean(c->liveReadbackKnown),
        boolean(c->restartRequiredForProof),boolean(c->manualInterventionRequired),boolean(c->communicationChanged),boolean(c->configurationInvalidated),
        c->matchingFields,c->verifiedFields,c->verificationCount,static_cast<unsigned long long>(c->startedUs),static_cast<unsigned long long>(c->deadlineUs),
        static_cast<unsigned long>(c->before.backupSourceId),boolean(c->before.completeBackupQualified)) ||
        !persistenceSnapshot(output,capacity,used,c->before.beforeConfig,c->before.beforeIdentity,c->before.stationary,c->before.beforeSerial,c->before.configurationGeneration) ||
        !append(output,capacity,used,",\"write_evidence\":") || !actionEvidence(output,capacity,used,c->writeEvidence) ||
        !append(output,capacity,used,",\"verification\":")) return false;
    if (c->verificationKnown) {
        if (!persistenceSnapshot(output,capacity,used,c->verification.config,c->verification.identity,c->verification.stationary,c->verification.serial,c->verification.configurationGeneration)) return false;
    } else if (!append(output,capacity,used,"null")) return false;
    if (!append(output,capacity,used,",\"restart_observed\":%s,\"restart_us\":%llu,\"restart_source\":%lu,\"fields\":[",
        boolean(c->verification.restartObserved),static_cast<unsigned long long>(c->verification.restartUs),static_cast<unsigned long>(c->verification.restartSourceId))) return false;
    for(uint8_t index=0;index<Ess::PERSISTENCE_FIELD_COUNT;++index) {
        const auto& f=c->fields[index];
        if ((index && !append(output,capacity,used,",")) || !append(output,capacity,used,"[%u,%u,%u,\"%s\",%s,%s]",
            f.reg,f.before,f.readback,f.sourceAccess?f.sourceAccess:"unresolved",boolean(f.readbackKnown),boolean(f.survivedRestart))) return false;
    }
    return append(output,capacity,used,"]}");
}
bool Console::appendReportSerial(std::size_t& used) noexcept {
    if (!used || output_[used - 1] != '}') return false;
    --used;
    return append(output_, sizeof(output_), used,
        ",\"host_serial\":{\"known\":%s,\"baud\":%lu,\"format\":\"%s\",\"generation\":%lu}}",
        boolean(reportingGeneration_ != 0), static_cast<unsigned long>(reportingGeneration_ ? reportingTuple_.baud : 0),
        reportingGeneration_ ? formatName(reportingTuple_.format) : "unknown", static_cast<unsigned long>(reportingGeneration_));
}

template<class Evidence> unsigned evidenceFrameError(const Evidence& e) { return static_cast<unsigned>(e.frameError); }
// TL57 evidence has no separate frame-error field; its status detail names the failed check.
inline unsigned evidenceFrameError(const MotorControlRS::Lichuan_TL57_RS485::ProbeEvidence&) { return 0; }
template<class Evidence>
bool discoveryEvidence(char* out, std::size_t capacity, std::size_t& used, const Evidence& e) {
    if (e.length > sizeof(e.raw)) return false;
    char raw[sizeof(e.raw)*2+1]; hex(e.raw,e.length,raw,sizeof(raw));
    return append(out,capacity,used,"[%u,%u,%u,\"%s\",%u,%s,%llu,%llu,%llu,%llu,%ld,%u,%s,\"%s\",%ld,%u]",
        e.first,e.count,static_cast<unsigned>(e.event),raw,static_cast<unsigned>(e.receivedLength),boolean(e.qualified),
        static_cast<unsigned long long>(e.attemptedUs),static_cast<unsigned long long>(e.earliestUs),
        static_cast<unsigned long long>(e.latestUs),static_cast<unsigned long long>(e.deliveredUs),
        static_cast<long>(e.transportDetail),static_cast<unsigned>(e.txAccepted),boolean(e.executionUnknown),
        MotorControlRS::errToString(e.status.code),static_cast<long>(e.status.detail),evidenceFrameError(e));
}
template<class Request, class Observation>
bool discoveryFinding(char* out, std::size_t capacity, std::size_t& used, const char* profile,
                      const Request& r, const Observation& p) {
    if (r.length > sizeof(r.bytes)) return false;
    char tx[sizeof(r.bytes)*2+1]; hex(r.bytes,r.length,tx,sizeof(tx));
    return append(out,capacity,used,
        "{\"profile\":\"%s\",\"target\":[%lu,%u,%lu],\"operation_id\":%lu,\"serial\":[%s,%lu,%u,%u,%u],\"tx_hex\":\"%s\","
        "\"started_us\":%llu,\"deadline_us\":%llu,\"outcome\":%u,\"confidence\":%u",
        profile, static_cast<unsigned long>(r.target.id), r.target.address, static_cast<unsigned long>(r.target.generation),
        static_cast<unsigned long>(r.operationId), boolean(r.activeSerial.known), static_cast<unsigned long>(r.activeSerial.baud),
        r.activeSerial.dataBits, static_cast<unsigned>(r.activeSerial.parity), r.activeSerial.stopBits, tx,
        static_cast<unsigned long long>(r.startedUs), static_cast<unsigned long long>(r.deadlineUs),
        static_cast<unsigned>(p.outcome), static_cast<unsigned>(p.confidence));
}
const char* scanProfileName(MotorControlRS::DriveProfile profile) {
    if (profile == MotorControlRS::DriveProfile::ESS_RS) return "ess_rs";
    if (profile == MotorControlRS::DriveProfile::LICHUAN_LC57BK) return LC57_PROFILE_ID;
    if (profile == MotorControlRS::DriveProfile::LICHUAN_TL57) return TL57_PROFILE_ID;
    return "unknown";
}

bool discoveryScan(char* out, std::size_t capacity, std::size_t& used, const DiscoveryScan* scan) {
    if (!scan) return append(out,capacity,used,"null");
    const auto& s=*scan;
    if (!scanProfile(s.settings.profile) || s.count>DISCOVERY_MAX_RESULTS ||
        s.settings.tupleCount>DISCOVERY_MAX_TUPLES) return false;
    if (!append(out,capacity,used,"{\"operation_id\":%lu,\"phase\":%u,\"outcome\":%u,\"owned\":%s,\"restored\":%s,\"released\":%s,\"cancel_requested\":%s,\"requests\":%u,\"count\":%u,\"tuple_index\":%u,\"address\":%u,\"started_us\":%llu,\"deadline_us\":%llu,\"finished_us\":%llu,\"original_target\":[%lu,%u,%lu],\"original_tuple\":",
        static_cast<unsigned long>(s.operationId),static_cast<unsigned>(s.phase),static_cast<unsigned>(s.outcome),boolean(s.owned),boolean(s.restored),boolean(s.released),boolean(s.cancelRequested),
        s.requests,s.count,s.tupleIndex,s.address,static_cast<unsigned long long>(s.startedUs),static_cast<unsigned long long>(s.deadlineUs),static_cast<unsigned long long>(s.finishedUs),
        static_cast<unsigned long>(s.originalTarget.id),s.originalTarget.address,static_cast<unsigned long>(s.originalTarget.generation)) ||
        !hostTuple(out,capacity,used,s.originalTuple) || !append(out,capacity,used,",\"original_serial_generation\":%lu,\"settings\":{\"first\":%u,\"last\":%u,\"query_ms\":%lu,\"overall_ms\":%lu,\"request_limit\":%u,\"result_limit\":%u,\"identity\":%s,\"past_silent\":%s,\"tuples\":[",
        static_cast<unsigned long>(s.originalSerialGeneration),s.settings.first,s.settings.last,static_cast<unsigned long>(s.settings.queryMs),static_cast<unsigned long>(s.settings.overallMs),s.settings.requestLimit,s.settings.resultLimit,boolean(s.settings.identity),boolean(s.settings.pastSilent))) return false;
    for(uint8_t i=0;i<s.settings.tupleCount;++i) if ((i && !append(out,capacity,used,",")) || !hostTuple(out,capacity,used,s.settings.tuples[i])) return false;
    static const char* const settles[]={"none","recovered","late_bytes","expired","read_error","transport_error"};
    if (static_cast<unsigned>(s.settle)>=sizeof(settles)/sizeof(settles[0]) || !append(out,capacity,used,"]},\"silent\":[")) return false;
    unsigned listed=0;
    for(unsigned address=1;address<=247;++address) if (s.silent[address/8] & (1U<<(address%8)))
        if ((listed++ && !append(out,capacity,used,",")) || !append(out,capacity,used,"%u",address)) return false;
    if (listed!=s.silentCount || !append(out,capacity,used,"],\"silent_count\":%u,\"settles\":%u,\"settle\":\"%s\",\"late_bytes\":%u,\"boundary_required\":%s,\"boundary_crossed\":%s",
        s.silentCount,s.settles,settles[static_cast<unsigned>(s.settle)],s.lateBytes,boolean(s.boundaryRequired),boolean(s.boundaryCrossed))) return false;
    if (!append(out,capacity,used,",\"evidence_columns\":[\"first\",\"count\",\"event\",\"raw_hex\",\"received_length\",\"qualified\",\"attempted_us\",\"earliest_us\",\"latest_us\",\"delivered_us\",\"transport_detail\",\"tx_accepted\",\"execution_unknown\",\"status\",\"detail\",\"frame_error\"],\"findings\":[")) return false;
    for(uint8_t i=0;i<s.count;++i) {
        if (i && !append(out,capacity,used,",")) return false;
        if (s.settings.profile == MotorControlRS::DriveProfile::LICHUAN_LC57BK) {
            const auto& f = s.lc57Findings[i];
            const auto& p = f.probe;
            char subdivision[8] = "null";
            if (p.rawSubdivisionKnown) std::snprintf(subdivision, sizeof(subdivision), "%u", p.rawSubdivision);
            if (!discoveryFinding(out,capacity,used,LC57_PROFILE_ID,f.request,p) ||
                !append(out,capacity,used,",\"raw_subdivision\":%s,\"execution\":\"%s\",\"manufacturer_confirmed\":false,"
                    "\"exact_model_confirmed\":false,\"collision_excluded\":false,\"probe\":",subdivision,executionName(p.execution)) ||
                !discoveryEvidence(out,capacity,used,p.provenance) || !append(out,capacity,used,"}")) return false;
            continue;
        }
        if (s.settings.profile == MotorControlRS::DriveProfile::LICHUAN_TL57) {
            // A raw version word only: no model, firmware or manufacturer claim.
            const auto& f = s.tl57Findings[i];
            const auto& p = f.probe;
            char version[8] = "null";
            if (p.rawVersionKnown) std::snprintf(version, sizeof(version), "%u", p.rawVersion);
            if (!discoveryFinding(out,capacity,used,TL57_PROFILE_ID,f.request,p) ||
                !append(out,capacity,used,",\"raw_version\":%s,\"execution\":\"%s\",\"manufacturer_confirmed\":false,"
                    "\"exact_model_confirmed\":false,\"collision_excluded\":false,\"probe\":",version,executionName(p.execution)) ||
                !discoveryEvidence(out,capacity,used,p.provenance) || !append(out,capacity,used,"}")) return false;
            continue;
        }
        const auto& f=s.findings[i];const auto& p=f.probe;const auto& r=f.request;
        if (!discoveryFinding(out,capacity,used,"ess_rs",r,p) ||
            !append(out,capacity,used,",\"raw_model_known\":%s,\"raw_model\":%u,\"probe\":",boolean(p.rawModelKnown),p.rawModel) ||
            !discoveryEvidence(out,capacity,used,p.provenance) || !append(out,capacity,used,",\"identity_attempted\":%s,\"identity_admission\":[%lu,%llu],\"identity_known\":%s,\"identity_ambiguous\":%s,\"collision_excluded\":%s,\"identity\":[%u,%u,%u,%u],\"identity_evidence\":",
            boolean(f.identityAttempted),static_cast<unsigned long>(f.identityOperationId),static_cast<unsigned long long>(f.identityDeadlineUs),boolean(f.identityKnown),boolean(f.identityAmbiguous),boolean(f.collisionExcluded),f.identity.rawModel,f.identity.rawVersion,f.identity.rawActiveNode,f.identity.rawDip) ||
            !discoveryEvidence(out,capacity,used,f.identityEvidence) || !append(out,capacity,used,"}")) return false;
    }
    return append(out,capacity,used,"]}");
}

void Console::beginWork() noexcept {
    if (outputFormat_ == Format::HUMAN && !outputPending() && host_.beginInteractiveWork)
        host_.beginInteractiveWork(host_.context);
}
void Console::parameterRead(uint32_t id, Ess::ReadKind kind, const char* suppliedAddress) noexcept {
    const char* command = readCommandName(kind);
    if (!host_.startTypedRead || !host_.snapshot) { error(id, command, "unavailable"); return; }
    uint32_t address = 0;
    if (suppliedAddress) {
        if (!number(suppliedAddress, address)) { error(id, command, "invalid_arguments"); return; }
    } else address = selectedAddress();
    if (address < 1 || address > 247) { error(id, command, "invalid_address"); return; }
    startTracked(id, command, static_cast<uint8_t>(address), [&](uint32_t& operationId) {
        return host_.startTypedRead(host_.context, id, static_cast<uint8_t>(address), kind, operationId);
    });
}
namespace {
const char* parameterWriteKind(ParameterWriteKind kind) {
    switch (kind) {
    case ParameterWriteKind::NONE: return "none";
    case ParameterWriteKind::HOME_RESTORE: return "home_restore";
    case ParameterWriteKind::VELOCITY_RESTORE: return "velocity_restore";
    case ParameterWriteKind::VELOCITY_SET: return "velocity_jog_set";
    }
    return "invalid";
}
bool writeEvidence(char* out, std::size_t size, std::size_t& used, const char* name, const Ess::ActionEvidence& e) {
    char rx[2 * Ess::ACTION_MAX_REPLY_BYTES + 1];
    hex(e.raw, e.length, rx, sizeof(rx));
    return append(out, size, used, ",\"%s\":{\"event\":%u,\"tx_accepted\":%lu,\"tx_complete\":%s,\"qualified\":%s,\"response_confirmed\":%s,\"execution_unknown\":%s,\"earliest_us\":%llu,\"latest_us\":%llu,\"delivered_us\":%llu,\"status\":\"%s\",\"detail\":%ld,\"rx_hex\":\"%s\"}",
        name, static_cast<unsigned>(e.event), static_cast<unsigned long>(e.txAccepted), boolean(e.txComplete), boolean(e.qualified),
        boolean(e.responseConfirmed), boolean(e.executionUnknown), static_cast<unsigned long long>(e.earliestUs),
        static_cast<unsigned long long>(e.latestUs), static_cast<unsigned long long>(e.deliveredUs),
        Core::errToString(e.status.code), static_cast<long>(e.status.detail), rx);
}
bool parameterWriteFields(char* out, std::size_t size, std::size_t& used, const ParameterWriteView& v) {
    bool fits = append(out, size, used, "\"kind\":\"%s\",\"operation_id\":%lu,\"snapshot_id\":%lu,\"address\":%u,\"target_generation\":%lu,\"configuration_generation\":%lu,\"serial_generation\":%lu,\"first\":%u,\"count\":%u,\"words\":[",
        parameterWriteKind(v.kind), static_cast<unsigned long>(v.operationId), static_cast<unsigned long>(v.snapshotId),
        v.target.address, static_cast<unsigned long>(v.target.generation), static_cast<unsigned long>(v.configurationGeneration),
        static_cast<unsigned long>(v.serialGeneration), v.first, v.count);
    for (uint8_t i = 0; fits && i < v.count && i < 6; ++i) fits = append(out, size, used, i ? ",%u" : "%u", v.words[i]);
    fits = fits && append(out, size, used, "],\"readback\":[");
    for (uint8_t i = 0; fits && v.readbackKnown && i < v.count && i < 6; ++i)
        fits = append(out, size, used, i ? ",%u" : "%u", v.readback[i]);
    fits = fits && append(out, size, used,
        "],\"pending\":%s,\"session_ok\":%s,\"readback_known\":%s,\"cancelled\":%s,\"unsettled\":%s,\"execution\":\"%s\",\"error\":\"%s\",\"started_us\":%llu,\"deadline_us\":%llu,\"finished_us\":%llu",
        boolean(v.pending), boolean(v.ok), boolean(v.readbackKnown), boolean(v.cancelled), boolean(v.unsettled),
        executionName(v.execution), v.error, static_cast<unsigned long long>(v.startedUs),
        static_cast<unsigned long long>(v.deadlineUs), static_cast<unsigned long long>(v.finishedUs)) &&
        writeEvidence(out, size, used, "write_evidence", v.writeEvidence) &&
        writeEvidence(out, size, used, "read_evidence", v.readEvidence);
    return fits;
}
bool persistenceWitness(char* out, std::size_t size, std::size_t& used, const PersistenceWitness* w) {
    if (!w) return append(out, size, used, "null");
    static const char* const names[] = {"none", "baseline", "ready", "saved", "marking", "marked",
                                        "restarting", "restarted", "restoring", "restored", "failed"};
    const unsigned phase = static_cast<unsigned>(w->phase);
    auto parameter = [&](const ParameterWriteView& v) {
        if (!v.operationId) return append(out, size, used, "null");
        return append(out, size, used, "{") && parameterWriteFields(out, size, used, v) && append(out, size, used, "}");
    };
    return phase < sizeof(names) / sizeof(*names) && append(out, size, used,
        "{\"phase\":\"%s\",\"boot_id\":%llu,\"address\":%u,\"binding\":%lu,\"serial_generation\":%lu,\"configuration_generation\":%lu,"
        "\"snapshot_id\":%lu,\"save_id\":%lu,\"baseline_source\":%lu,\"baseline_us\":%llu,\"stored\":[%u,%u,%u],"
        "\"prior_id\":%lu,\"prior_us\":%llu,\"prior\":[%u,%u,%u],\"marker\":",
        names[phase], static_cast<unsigned long long>(w->bootId), w->address, static_cast<unsigned long>(w->binding),
        static_cast<unsigned long>(w->serialGeneration),
        static_cast<unsigned long>(w->configurationGeneration), static_cast<unsigned long>(w->snapshotId),
        static_cast<unsigned long>(w->saveId), static_cast<unsigned long>(w->baselineSource),
        static_cast<unsigned long long>(w->baselineUs), w->stored[0], w->stored[1], w->stored[2],
        static_cast<unsigned long>(w->priorId), static_cast<unsigned long long>(w->priorUs), w->prior[0], w->prior[1], w->prior[2]) &&
        parameter(w->marker) && append(out, size, used,
        ",\"observation_source\":%lu,\"observed_us\":%llu,\"power_cycle\":%s,\"after_id\":%lu,\"after_us\":%llu,"
        "\"after\":[%u,%u,%u],\"error\":\"%s\",\"restore\":",
        static_cast<unsigned long>(w->observationSource), static_cast<unsigned long long>(w->observedUs), boolean(w->powerCycle),
        static_cast<unsigned long>(w->afterId), static_cast<unsigned long long>(w->afterUs),
        w->after[0], w->after[1], w->after[2], w->error) &&
        parameter(w->restore) && append(out, size, used, "}");
}
} // namespace
// One reply for admission and inspection: the result of this command and the
// current session, which a refusal leaves unchanged. Poll with `... inspect`.
void Console::parameterWrite(uint32_t id, const char* command, const ParameterWriteRequest* request) noexcept {
    if (!host_.parameterWrite) { error(id, command, "unavailable"); return; }
    ParameterWriteView v;
    const Action result = host_.parameterWrite(host_.context, request, v);
    std::size_t used = 0;
    bool fits = append(output_, sizeof(output_), used,
        "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"ok\":%s,\"result\":\"%s\",\"request\":\"%s\",",
        static_cast<unsigned long>(id), command, boolean(result == Action::OK), actionName(result), request ? "write" : "inspect") &&
        parameterWriteFields(output_, sizeof(output_), used, v);
    // A refused write names its cause when the route recorded one (wired bench 14).
    SettingsRefusal refusal;
    if (fits && result != Action::OK && request && host_.settingsRefusal && host_.settingsRefusal(host_.context, refusal) &&
        refusal.reason)
        fits = append(output_, sizeof(output_), used, ",\"reason\":\"%s\",\"read_first\":\"%s\"", refusal.reason,
            refusal.readFirst ? refusal.readFirst : "none");
    fits = fits && append(output_, sizeof(output_), used, "}");
    if (!fits) { error(id, command, "output_full"); return; }
    emit();
}
namespace {
bool velocityCellJson(char* out, std::size_t size, std::size_t& used, const char* name, const VelocityCell& c) {
    return append(out, size, used, ",\"%s\":{\"rpm\":%d,\"acceleration\":%u,\"deceleration\":%u,\"subdivision\":%u,\"duration_ms\":%lu,\"stop\":\"%s\",\"rate\":%lu}",
        name, c.rpm, c.accelerationTime, c.decelerationTime, c.subdivision, static_cast<unsigned long>(c.durationMs),
        c.stop == VelocityStop::FAST ? "fast" : "normal", static_cast<unsigned long>(velocityRate(c.rpm, c.subdivision)));
}
} // namespace
// Velocity limits (wired bench 14): local, never bus traffic; the reply shows
// the active envelope after the call, which a refusal leaves unchanged.
void Console::velocityLimitsReply(uint32_t id, const VelocityLimitsCommand& request) noexcept {
    VelocityLimitsView v;
    const Action result = host_.velocityLimits(host_.context, &request, v);
    const char* requestName = request.kind == VelocityLimitsCommandKind::QUALIFY ? "qualify" :
        request.kind == VelocityLimitsCommandKind::RAISE ? "raise" : request.kind == VelocityLimitsCommandKind::RESET ? "reset" : "show";
    std::size_t used = 0;
    bool fits = append(output_, sizeof(output_), used,
        "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"velocity-limits\",\"ok\":%s,\"result\":\"%s\",\"request\":\"%s\",\"reason\":\"%s\",\"bus_traffic\":false,\"source\":\"%s\",\"address\":%u,\"max_rpm\":%u,\"max_duration_ms\":%lu,\"subdivision\":%u,\"max_rate\":%lu,\"poll_ms\":%lu,\"stop_budget_ms\":%lu,\"legacy\":{\"max_rpm\":%u,\"max_duration_ms\":%lu},\"cell_armed\":%s,\"raised\":%s,\"consumed_operation_id\":%lu,\"promoted_count\":%u",
        static_cast<unsigned long>(id), boolean(result == Action::OK), result == Action::OK ? "done" : actionName(result), requestName,
        v.reason ? v.reason : "none", velocityLimitsSourceName(v.source), v.address, v.maximumRpm,
        static_cast<unsigned long>(v.maximumDurationMs), v.subdivision, static_cast<unsigned long>(v.maximumRate),
        static_cast<unsigned long>(v.pollMs), static_cast<unsigned long>(v.stopBudgetMs), VELOCITY_LEGACY_MAX_RPM,
        static_cast<unsigned long>(VELOCITY_LEGACY_MAX_DURATION_MS), boolean(v.cellArmed), boolean(v.raised),
        static_cast<unsigned long>(v.consumedOperationId), v.promotedCount);
    if (fits && v.cellArmed) fits = velocityCellJson(output_, sizeof(output_), used, "cell", v.cell);
    fits = fits && append(output_, sizeof(output_), used, "}");
    if (!fits) { error(id, "velocity-limits", "output_full"); return; }
    emit();
}
// Position limits (wired bench 16): local, never bus traffic; the reply shows
// the active limits after the call, which a refusal leaves unchanged.
void Console::positionLimitsReply(uint32_t id, const PositionLimitsCommand& request) noexcept {
    PositionLimitsView v;
    const Action result = host_.positionLimits(host_.context, &request, v);
    const char* requestName = request.kind == PositionLimitsCommandKind::SET ? "set" :
        request.kind == PositionLimitsCommandKind::DEFAULT ? "default" : "show";
    const Core::ESS_RS::PositionLimits defaults;
    std::size_t used = 0;
    const bool fits = append(output_, sizeof(output_), used,
        "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"position-limits\",\"ok\":%s,\"result\":\"%s\",\"request\":\"%s\",\"reason\":\"%s\",\"bus_traffic\":false,\"source\":\"%s\",\"case\":\"%s\",\"address\":%u,\"max_rpm\":%u,\"max_rate\":%lu,\"min_ramp\":%u,\"subdivision\":%u,\"maximum_position_rpm\":%u,\"default_maximum_position_rpm\":%u,\"install_binding\":%lu,\"install_configuration\":%lu,\"defaults\":{\"max_rpm\":%u,\"max_rate\":%lu,\"min_ramp\":%u}}",
        static_cast<unsigned long>(id), boolean(result == Action::OK), result == Action::OK ? "done" : actionName(result), requestName,
        v.reason ? v.reason : "none", positionLimitsSourceName(v.source), v.caseName, v.address, v.limits.maximumRpm,
        static_cast<unsigned long>(v.limits.maximumCommandRate), v.limits.minimumRampTime, v.subdivision, v.maximumRpm, v.defaultRpm,
        static_cast<unsigned long>(v.installBinding), static_cast<unsigned long>(v.installConfiguration), defaults.maximumRpm,
        static_cast<unsigned long>(defaults.maximumCommandRate), defaults.minimumRampTime);
    if (!fits) { error(id, "position-limits", "output_full"); return; }
    emit();
}
// Control and tuning candidates (wired bench 15): local, never bus traffic. A
// check reports the decision of the ordinary admission for one field.
void Console::candidatesReply(uint32_t id, const CandidatesCommand& request) noexcept {
    CandidatesView v;
    const Action result = host_.candidates(host_.context, request, v);
    const char* requestName = request.kind == CandidatesCommandKind::CHECK ? "check" :
        request.kind == CandidatesCommandKind::THRESHOLD ? "threshold" : request.kind == CandidatesCommandKind::RESET ? "reset" : "show";
    std::size_t used = 0;
    bool fits = append(output_, sizeof(output_), used,
        "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"tuning-candidates\",\"ok\":%s,\"result\":\"%s\",\"request\":\"%s\",\"bus_traffic\":false,\"address\":%u,\"threshold_active\":%s,\"threshold_value\":%u,\"threshold_ordinary_max\":%u",
        static_cast<unsigned long>(id), boolean(result == Action::OK), result == Action::OK ? "done" : actionName(result), requestName,
        v.address, boolean(v.thresholdActive), v.thresholdValue, DEVIATION_THRESHOLD_ORDINARY_MAX);
    if (fits && request.kind == CandidatesCommandKind::CHECK) {
        const bool control = request.group == Ess::DriverGroup::CONTROL_SETTINGS;
        const Probe::CandidateRow* row = candidateRow(request.group, request.slot);
        fits = append(output_, sizeof(output_), used,
            ",\"checked_address\":%u,\"group\":\"%s\",\"field\":\"%s\",\"value\":%u,\"admitted\":%s,\"rule\":\"%s\",\"reason\":\"%s\",\"pin_known\":%s,\"pin_operation_id\":%lu,\"pin_word\":%u,\"core_status\":\"%s\",\"core_detail\":%ld,\"effect\":\"%s\"",
            v.checkedAddress, control ? "control_settings" : tuningName(request.group), row ? row->name : "unknown", request.value,
            boolean(v.admitted), v.rule, v.reason, boolean(v.pinKnown), static_cast<unsigned long>(v.pinOperationId), v.pinWord,
            Core::errToString(static_cast<Core::Err>(v.coreCode)), static_cast<long>(v.coreDetail), row ? row->effect : "none");
    }
    fits = fits && append(output_, sizeof(output_), used, "}");
    if (!fits) { error(id, "tuning-candidates", "output_full"); return; }
    emit();
}
namespace {
const char* inputActionState(Core::ActionState state) {
    switch (state) {
    case Core::ActionState::EMPTY: return "empty";
    case Core::ActionState::ACTIVE: return "active";
    case Core::ActionState::SUCCEEDED: return "succeeded";
    case Core::ActionState::FAILED: return "failed";
    }
    return "unknown";
}
const char* terminalName(uint8_t terminal) {
    static const char* const names[4] = {"x0", "x1", "x2", "x3"};
    return terminal < 4 ? names[terminal] : "unknown";
}
bool inputStartResult(char* out, std::size_t size, std::size_t& used, const Ess::InputStartResult& r, bool known) {
    if (!append(out, size, used, ",\"result\":{\"known\":%s", boolean(known))) return false;
    if (!known) return append(out, size, used, "}");
    bool fits = append(out, size, used,
        ",\"effect\":\"%s\",\"state\":\"%s\",\"outcome\":\"%s\",\"execution\":\"%s\",\"start\":\"%s\",\"completion\":\"%s\",\"further\":\"%s\",\"missing\":[",
        inputStartEffectName(r.effect), inputActionState(r.state), inputStartOutcomeName(r.outcome),
        r.execution == Ess::InputStartExecution::OBSERVED ? "observed" : "not_observed", inputStartEvidenceName(r.start),
        inputStartCompletionName(r.completion), inputStartFurtherName(r.further));
    bool first = true;
    for (std::size_t bit = 0; fits && bit < sizeof(INPUT_START_MISSING_NAMES) / sizeof(INPUT_START_MISSING_NAMES[0]); ++bit)
        if (r.missing & (1u << bit)) { fits = append(out, size, used, first ? "\"%s\"" : ",\"%s\"", INPUT_START_MISSING_NAMES[bit]); first = false; }
    return fits && append(out, size, used,
        "],\"source_commanded\":%s,\"source_active\":%s,\"input_observed\":%s,\"stop_input_observed\":%s,\"stop_input_us\":%llu,\"on_us\":%llu,\"off_us\":%llu,\"change_observed\":%s,\"running_observed\":%s,\"change_start_us\":%llu,\"change_end_us\":%llu,\"stop_requested\":%s,\"stopped_after_stop\":%s,\"stop_id\":%lu,\"position_known\":%s,\"position_change\":%lld,\"last_request_us\":%llu,\"last_reply_us\":%llu,\"expected_known\":%s,\"expected_change\":%lld,\"position_matches\":%s,\"completed_us\":%llu,\"completed_change\":%lld,\"arrived\":%s,\"arrived_us\":%llu,\"settled\":%s,\"settled_us\":%llu,\"samples\":%lu,\"lost_samples\":%lu,\"late_samples\":%lu,\"spacing_us\":{\"min\":%lu,\"median\":%lu,\"max\":%lu,\"count\":%lu},\"code\":\"%s\",\"detail\":%ld}",
        boolean(r.sourceCommanded), boolean(r.sourceActive), boolean(r.inputObserved), boolean(r.stopInputObserved),
        static_cast<unsigned long long>(r.stopInputUs), static_cast<unsigned long long>(r.onUs), static_cast<unsigned long long>(r.offUs), boolean(r.changeObserved),
        boolean(r.runningObserved), static_cast<unsigned long long>(r.changeStartUs), static_cast<unsigned long long>(r.changeEndUs),
        boolean(r.stopRequested), boolean(r.stoppedAfterStop), static_cast<unsigned long>(r.stopId), boolean(r.positionKnown),
        static_cast<long long>(r.positionChange), static_cast<unsigned long long>(r.lastRequestUs),
        static_cast<unsigned long long>(r.lastReplyEndUs), boolean(r.expectedKnown), static_cast<long long>(r.expectedChange),
        boolean(r.positionMatches), static_cast<unsigned long long>(r.completedUs), static_cast<long long>(r.completedChange),
        boolean(r.arrived), static_cast<unsigned long long>(r.arrivedUs), boolean(r.settled), static_cast<unsigned long long>(r.settledUs),
        static_cast<unsigned long>(r.samples), static_cast<unsigned long>(r.lostSamples),
        static_cast<unsigned long>(r.lateSamples), static_cast<unsigned long>(r.spacingMinUs), static_cast<unsigned long>(r.spacingMedianUs),
        static_cast<unsigned long>(r.spacingMaxUs), static_cast<unsigned long>(r.spacingCount), Core::errToString(r.status.code),
        static_cast<long>(r.status.detail));
}
bool words(char* out, std::size_t size, std::size_t& used, const char* name, const uint16_t* values, std::size_t count) {
    bool fits = append(out, size, used, ",\"%s\":[", name);
    for (std::size_t i = 0; fits && i < count; ++i) fits = append(out, size, used, i ? ",%u" : "%u", values[i]);
    return fits && append(out, size, used, "]");
}
} // namespace
// One reply for every input-start call: this call's result and reason, and the
// current session, which a refusal leaves unchanged. Poll with `arm inspect ID`.
void Console::inputStart(uint32_t id, const char* command, const InputStartCommand& request) noexcept {
    if (!host_.inputStart) { error(id, command, "unavailable"); return; }
    const InputStartView* view = nullptr;
    InputStartReply reply;
    const Action result = host_.inputStart(host_.context, request, view, reply);
    static const InputStartView empty;
    const InputStartView& v = view ? *view : empty;
    const char* requestName = request.kind == InputStartCommandKind::ARM ? "arm" : request.kind == InputStartCommandKind::TRIGGER ?
        "trigger" : request.kind == InputStartCommandKind::DISARM ? "disarm" : "inspect";
    const bool async = request.kind == InputStartCommandKind::ARM || request.kind == InputStartCommandKind::TRIGGER;
    std::size_t used = 0;
    bool fits = append(output_, sizeof(output_), used,
        "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"ok\":%s,\"result\":\"%s\",\"request\":\"%s\",\"reason\":\"%s\",\"refused_address\":%u,\"operation_id\":%lu,\"bus_traffic\":%s",
        static_cast<unsigned long>(id), command, boolean(result == Action::OK),
        result == Action::OK ? (async ? "accepted" : "done") : actionName(result), requestName, reply.reason ? reply.reason : "none",
        reply.address, static_cast<unsigned long>(reply.operationId), boolean(result == Action::OK && async));
    fits = fits && append(output_, sizeof(output_), used,
        ",\"session\":{\"operation_id\":%lu,\"kind\":\"%s\",\"terminal\":\"%s\",\"mode\":\"%s\",\"group\":%s,\"phase\":\"%s\",\"error\":\"%s\",\"poll_ms\":%lu,\"window_ms\":%lu,\"started_us\":%llu,\"armed_us\":%llu,\"finished_us\":%llu",
        static_cast<unsigned long>(v.operationId), inputStartKindName(v.kind), terminalName(v.terminal),
        v.mode == InputStartMode::ABSOLUTE ? "absolute" : "relative", boolean(v.group), inputStartPhaseName(v.phase), v.error,
        static_cast<unsigned long>(v.pollMs), static_cast<unsigned long>(v.windowMs), static_cast<unsigned long long>(v.startedUs),
        static_cast<unsigned long long>(v.armedUs), static_cast<unsigned long long>(v.finishedUs));
    fits = fits && append(output_, sizeof(output_), used,
        ",\"source\":{\"state\":\"%s\",\"triggered\":%s,\"output\":%s%s%s,\"width_ms\":%lu,\"on_us\":%llu,\"off_us\":%llu,\"evidence\":\"controller_gpio_write\"}",
        inputSourceName(v.source), boolean(v.triggered), v.outputKnown ? "\"" : "", v.outputKnown ? BenchIo::outputName(v.output) : "null",
        v.outputKnown ? "\"" : "", static_cast<unsigned long>(v.widthMs), static_cast<unsigned long long>(v.onUs),
        static_cast<unsigned long long>(v.offUs));
    fits = fits && append(output_, sizeof(output_), used,
        ",\"isolation\":{\"decided\":%s,\"admitted\":%s,\"row\":\"%s\",\"address\":%u,\"reason\":\"%s\",\"max_read_age_ms\":%lu,\"rows\":[",
        boolean(v.decided), boolean(v.admitted), v.decisionRow, v.decisionAddress, v.decisionReason,
        static_cast<unsigned long>(INPUT_START_MAX_READ_AGE_MS));
    for (uint8_t i = 0; fits && i < v.rowCount && i < INPUT_START_MEMBERS; ++i) {
        const auto& row = v.rows[i];
        fits = append(output_, sizeof(output_), used,
            "%s{\"address\":%u,\"member\":%s,\"row\":\"%s\",\"admit\":%s,\"reason\":\"%s\",\"io_known\":%s,\"state_known\":%s",
            i ? "," : "", row.address, boolean(row.member), row.row, boolean(row.admit), row.reason, boolean(row.ioKnown), boolean(row.stateKnown)) &&
            words(output_, sizeof(output_), used, "io", row.io, 5) && words(output_, sizeof(output_), used, "state", row.state, 7) &&
            append(output_, sizeof(output_), used, ",\"io_started_us\":%llu,\"state_started_us\":%llu,\"state_reply_us\":%llu,\"io_age_us\":%lu,\"state_age_us\":%lu",
                static_cast<unsigned long long>(row.ioStartedUs), static_cast<unsigned long long>(row.stateStartedUs),
                static_cast<unsigned long long>(row.stateReplyUs), static_cast<unsigned long>(row.ioAgeUs), static_cast<unsigned long>(row.stateAgeUs)) &&
            append(output_, sizeof(output_), used, ",\"stored_known\":%s,\"mode\":%u", boolean(row.storedKnown), row.mode) &&
            words(output_, sizeof(output_), used, "stored", row.stored, 5) &&
            append(output_, sizeof(output_), used, ",\"stored_started_us\":%llu,\"stored_age_us\":%lu}",
                static_cast<unsigned long long>(row.storedStartedUs), static_cast<unsigned long>(row.storedAgeUs));
    }
    fits = fits && append(output_, sizeof(output_), used,
        "]},\"capacity\":{\"debug_overwrites\":%lu,\"aux1_overwrites\":%lu,\"stop_service_delay_max_us\":%llu},\"members\":[",
        static_cast<unsigned long>(v.debugOverwrites), static_cast<unsigned long>(v.aux1Overwrites),
        static_cast<unsigned long long>(v.stopServiceDelayMaxUs));
    for (uint8_t i = 0; fits && i < v.count && i < INPUT_START_MEMBERS; ++i) {
        const auto& m = v.members[i];
        fits = append(output_, sizeof(output_), used,
            "%s{\"address\":%u,\"configuration_generation\":%lu,\"function\":%u,\"polarity\":%u,\"position_mode\":%u,\"staged\":%s,\"stage_operation_id\":%lu,\"stage_execution\":\"%s\"",
            i ? "," : "", m.address, static_cast<unsigned long>(m.configurationGeneration), m.function, m.polarity, m.positionMode,
            boolean(m.staged), static_cast<unsigned long>(m.stageOperationId), executionName(m.stageExecution)) &&
            words(output_, sizeof(output_), used, "staged_words", m.stagedWords, 5) &&
            append(output_, sizeof(output_), used, ",\"record\":%u,\"record_operation_id\":%lu,\"record_target\":%ld",
                m.record, static_cast<unsigned long>(m.recordOperationId), static_cast<long>(m.recordTarget)) &&
            words(output_, sizeof(output_), used, "record_words", m.recordWords, 5) &&
            append(output_, sizeof(output_), used, ",\"selector_terminals\":[%u,%u,%u]", m.selectorTerminals[0],
                m.selectorTerminals[1], m.selectorTerminals[2]) &&
            append(output_, sizeof(output_), used, ",\"layout\":\"%s\",\"selector_count\":%u,\"stored_rpm\":%d,\"expected_direction\":%d",
                inputStartLayoutName(m.layout), m.selectorCount, m.storedRpm, m.expectedDirection) &&
            append(output_, sizeof(output_), used,
                ",\"expected_displacement\":%lld,\"expected_endpoint\":%ld,\"baseline_position\":%ld,\"assignment_known\":%s,\"assignment\":%u,\"stop_id\":%lu,\"stop_result\":\"%s\",\"stop_service_delay_us\":%llu",
                static_cast<long long>(m.expectedDisplacement), static_cast<long>(m.expectedEndpoint), static_cast<long>(m.baselinePosition),
                boolean(m.assignmentKnown), m.assignment, static_cast<unsigned long>(m.stopId), m.stopResult,
                static_cast<unsigned long long>(m.stopServiceDelayUs)) &&
            inputStartResult(output_, sizeof(output_), used, m.result, m.resultKnown) && append(output_, sizeof(output_), used, "}");
    }
    fits = fits && append(output_, sizeof(output_), used, "]}}");
    if (!fits) { error(id, command, "output_full"); return; }
    emit();
}
void Console::qualificationReply(uint32_t id, const char* command, const char* result,
                                 const char* label, const char* value, bool ok, int8_t terminal) noexcept {
    std::size_t used = 0;
    const bool fits = append(output_, sizeof(output_), used,
        "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"ok\":%s,\"result\":\"%s\"",
        static_cast<unsigned long>(id), command, boolean(ok), result) &&
        (!label || append(output_, sizeof(output_), used, ",\"%s\":\"%s\"", label, value)) &&
        (terminal < 0 || terminal > 3 || append(output_, sizeof(output_), used, ",\"terminal\":\"x%d\"", terminal)) &&
        append(output_, sizeof(output_), used, "}");
    if (!fits) { error(id, command, "output_full"); return; }
    emit();
}
// Every route is local: a refusal or an accepted statement causes no bus traffic.
void Console::qualificationRoute(uint32_t id, QualificationRoute route, const char* const* tokens, std::size_t count) noexcept {
    QualificationCommand request;
    request.route = route;
    const bool relation = route == QualificationRoute::START_SPEED_RELATION;
    request.revoke = !relation && count == 1 && !std::strcmp(tokens[0], "revoke");
    const char* const installNames[] = {"home-qualification-install", "velocity-qualification-install", "position-clear-qualification-install", "motion-profile-start-speed-relation"};
    const char* const revokeNames[] = {"home-qualification-revoke", "velocity-qualification-revoke", "position-clear-qualification-revoke", "motion-profile-start-speed-relation"};
    const char* command = (request.revoke ? revokeNames : installNames)[static_cast<uint8_t>(route)];
    if (!host_.qualification) { error(id, command, "unavailable"); return; }
    const char* rejected = nullptr;
    const char* named = nullptr;
    if (relation) {
        uint32_t raw = 0, minimum = 0, address = 0;
        auto& expected = request.expected;
        if ((count != 2 && count != 6) || !number(tokens[0], raw) || raw > 3000 ||
            !number(tokens[1], minimum) || !minimum || minimum > 3000 ||
            (count == 6 && (!number(tokens[2], address) || !address || address > 247 ||
                !number(tokens[3], expected.bindingGeneration) || !expected.bindingGeneration ||
                !number(tokens[4], expected.configurationGeneration) || !expected.configurationGeneration ||
                !number(tokens[5], expected.serialGeneration) || !expected.serialGeneration)))
            rejected = "invalid_arguments";
        expected.address = static_cast<uint8_t>(address);
        request.rawStartSpeed = static_cast<uint16_t>(raw); request.minimumRpm = static_cast<uint16_t>(minimum);
    } else if (!request.revoke) {
        if (!count || std::strcmp(tokens[0], "install")) rejected = "invalid_arguments";
        else if (route == QualificationRoute::HOME) rejected = parseHomeQualification(tokens + 1, count - 1, request, named);
        else if (route == QualificationRoute::VELOCITY)
            rejected = QualificationFacts::parse(tokens + 1, count - 1, QualificationFacts::VELOCITY,
                sizeof(QualificationFacts::VELOCITY) / sizeof(QualificationFacts::VELOCITY[0]), request, named);
        else rejected = QualificationFacts::parse(tokens + 1, count - 1, QualificationFacts::POSITION_CLEAR,
                sizeof(QualificationFacts::POSITION_CLEAR) / sizeof(QualificationFacts::POSITION_CLEAR[0]), request, named);
    }
    if (rejected) { qualificationReply(id, command, rejected, named ? "fact" : nullptr, named); return; }
    const QualificationReply reply = host_.qualification(host_.context, request);
    if (reply.result == Action::OK && relation) {
        const auto& binding = reply.installed;
        std::size_t used = 0;
        if (!append(output_, sizeof(output_), used,
            "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"ok\":true,\"result\":\"done\","
            "\"bus_traffic\":false,\"address\":%u,\"binding_generation\":%lu,\"configuration_generation\":%lu,"
            "\"serial_generation\":%lu,\"raw_word\":%u,\"minimum_rpm\":%u,\"qualified_us\":%llu,\"maximum_age_us\":%llu}",
            static_cast<unsigned long>(id), command, binding.address, static_cast<unsigned long>(binding.bindingGeneration),
            static_cast<unsigned long>(binding.configurationGeneration), static_cast<unsigned long>(binding.serialGeneration),
            request.rawStartSpeed, request.minimumRpm, static_cast<unsigned long long>(reply.qualifiedUs),
            static_cast<unsigned long long>(reply.maximumAgeUs))) { error(id, command, "output_full"); return; }
        emit();
        return;
    }
    if (reply.result == Action::OK) { qualificationReply(id, command, "done", nullptr, nullptr, true); return; }
    qualificationReply(id, command, reply.reason ? reply.reason : actionName(reply.result),
        reply.readFirst ? "read_first" : nullptr, reply.readFirst, false, reply.terminal);
}
void Console::ioQualificationRoute(uint32_t id, const char* const* tokens, std::size_t count) noexcept {
    using Kind = IoQualificationCommand::Kind;
    const char* command = count && !std::strcmp(tokens[0], "inspect") ? "io-qualification-inspect" :
        count && !std::strcmp(tokens[0], "revoke") ? "io-qualification-revoke" : "io-qualification-install";
    if (!host_.ioQualification) { error(id, command, "unavailable"); return; }
    IoQualificationCommand request;
    const char* named = nullptr;
    if (const char* rejected = IoQualificationConsole::parse(tokens, count, request, named)) {
        qualificationReply(id, command, rejected, named ? "fact" : nullptr, named); return;
    }
    IoQualification view;
    bool valid = false;
    const QualificationReply reply = host_.ioQualification(host_.context, request, view, valid);
    if (reply.result != Action::OK) {
        qualificationReply(id, command, reply.reason ? reply.reason : actionName(reply.result),
            reply.readFirst ? "read_first" : nullptr, reply.readFirst); return;
    }
    if (request.kind != Kind::INSPECT) {
        qualificationReply(id, command, "done", nullptr, nullptr, true); return;
    }
    const bool input = request.terminal < 4;
    std::size_t used = 0;
    if (!append(output_, sizeof(output_), used,
        "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"ok\":true,\"result\":\"done\",\"present\":%s,\"valid\":%s,\"member\":%s,\"address\":%u,\"terminal\":\"%c%u\",\"purpose\":\"%s\",\"target\":%lu,\"generation\":%lu,\"configuration_generation\":%lu,\"settings_operation_id\":%lu,\"state_operation_id\":%lu,\"wiring\":%u,\"previous_function\":%u,\"previous_polarity\":%u,\"previous_custom\":%u,\"function\":%u,\"polarity\":%u,\"custom\":%u,\"reported_inputs\":%u,\"reported_outputs\":%u,\"observed_earliest_us\":%llu,\"observed_latest_us\":%llu,\"qualified_us\":%llu,\"maximum_age_us\":%llu,\"facts_supplied\":%s,\"mapping\":\"%s\",\"triggers_inhibited\":%s,\"protection_removal\":%s,\"load\":\"%s\",\"allowed_levels\":%u,\"bus_traffic\":false}",
        static_cast<unsigned long>(id), command, boolean(view.target.id != 0), boolean(valid), boolean(view.target.id ? view.member : request.member),
        view.target.id ? view.target.address : request.address, input ? 'x' : 'y',
        view.target.id ? (input ? view.terminal : view.terminal - 4) : (input ? request.terminal : request.terminal - 4),
        IoQualificationConsole::purposeName(view.target.id ? view.purpose : request.purpose),
        static_cast<unsigned long>(view.target.id), static_cast<unsigned long>(view.target.generation),
        static_cast<unsigned long>(view.configurationGeneration), static_cast<unsigned long>(view.settingsOperationId),
        static_cast<unsigned long>(view.stateOperationId), static_cast<unsigned>(view.wiring),
        view.previousFunction, view.previousPolarity, view.previousCustom, view.function, view.polarity, view.custom,
        view.reportedInputs, view.reportedOutputs, static_cast<unsigned long long>(view.observedEarliestUs),
        static_cast<unsigned long long>(view.observedLatestUs), static_cast<unsigned long long>(view.qualifiedUs),
        static_cast<unsigned long long>(view.maximumAgeUs), boolean(input ? view.input.supplied : view.output.supplied),
        IoQualificationConsole::mappingName(input ? view.input.statusMapping : view.output.statusMapping),
        boolean(view.input.externalTriggersInhibited), boolean(view.input.protectionRemovalQualified),
        IoQualificationConsole::loadName(view.output.load), view.output.allowedLevels)) {
        error(id, command, "output_full"); return;
    }
    emit();
}
// Wired bench 17: communication and persistence facts, the restart fact and
// the custom node record and restore. Statements are local; the node restore
// runs inside a persistence snapshot's lease.
namespace {
struct NamedFact { const char* name; bool* field; bool required; };
// Returns nullptr or the refusal; named is the offending fact.
const char* parseNamedFacts(const char* const* tokens, std::size_t count, NamedFact* facts, std::size_t factCount,
                            const char*& named) noexcept {
    for (std::size_t i = 0; i < count; ++i) {
        NamedFact* match = nullptr;
        for (std::size_t f = 0; f < factCount; ++f) if (!std::strcmp(tokens[i], facts[f].name)) match = facts + f;
        if (!match) {
            named = "unprintable";
            bool safe = tokens[i][0] != '\0';
            for (const char* c = tokens[i]; *c; ++c)
                safe = safe && ((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '-' || *c == '_');
            if (safe) named = tokens[i];
            return "unknown_fact";
        }
        if (*match->field) { named = match->name; return "duplicate_fact"; }
        *match->field = true;
    }
    for (std::size_t f = 0; f < factCount; ++f)
        if (facts[f].required && !*facts[f].field) { named = facts[f].name; return "missing_fact"; }
    return nullptr;
}
// 1..8 hex digits, nonzero.
bool hexToken(const char* text, uint32_t& value) noexcept {
    uint32_t result = 0; std::size_t digits = 0;
    for (const char* c = text; *c; ++c, ++digits) {
        const int d = *c >= '0' && *c <= '9' ? *c - '0' : *c >= 'a' && *c <= 'f' ? *c - 'a' + 10 :
            *c >= 'A' && *c <= 'F' ? *c - 'A' + 10 : -1;
        if (d < 0 || digits == 8) return false;
        result = (result << 4) | static_cast<uint32_t>(d);
    }
    if (!digits || !result) return false;
    value = result; return true;
}
const char* factsValidityName(FactsValidity v) {
    switch (v) {
    case FactsValidity::VALID: return "valid";
    case FactsValidity::EXPIRED: return "expired";
    case FactsValidity::BINDING_CHANGED: return "binding_changed";
    case FactsValidity::CONFIGURATION_CHANGED: return "configuration_changed";
    case FactsValidity::HOST_CHANGED: return "host_changed";
    case FactsValidity::NONE: break;
    }
    return "none";
}
const char* nodeKindName(NodeCommandKind k) {
    return k == NodeCommandKind::RECORD ? "record" : k == NodeCommandKind::RESTORE ? "restore" : "inspect";
}
} // namespace
void Console::communicationFactsRoute(uint32_t id, const char* const* tokens, std::size_t count) noexcept {
    const char* verb = count ? tokens[0] : "";
    const char* command = !std::strcmp(verb, "install") ? "communication-qualification-install" :
        !std::strcmp(verb, "revoke") ? "communication-qualification-revoke" : "communication-qualification-inspect";
    if (!host_.communicationFacts) { error(id, command, "unavailable"); return; }
    CommunicationFactsCommand request;
    const char* rejected = nullptr;
    const char* named = nullptr;
    if (count == 1 && !std::strcmp(verb, "inspect")) request.action = FactsAction::INSPECT;
    else if (count == 1 && !std::strcmp(verb, "revoke")) request.action = FactsAction::REVOKE;
    else if (count >= 3 && !std::strcmp(verb, "install")) {
        request.action = FactsAction::INSTALL;
        uint32_t value = 0;
        if (!std::strcmp(tokens[1], "address")) {
            request.request.field = Ess::CommunicationField::ADDRESS;
            if (!number(tokens[2], value) || value < 1 || value > 247) rejected = "invalid_address";
            request.request.address = static_cast<uint16_t>(value);
        } else if (!std::strcmp(tokens[1], "baud")) {
            request.request.field = Ess::CommunicationField::BAUD;
            if (!number(tokens[2], value) || (value != 115200 && value != 38400 && value != 19200 && value != 9600)) rejected = "invalid_baud";
            request.request.baud = static_cast<Ess::BaudRateCode>(value == 115200 ? 0 : value == 38400 ? 1 : value == 19200 ? 2 : 3);
        } else if (!std::strcmp(tokens[1], "format")) {
            HostFormat format = HostFormat::N8_1;
            request.request.field = Ess::CommunicationField::FORMAT;
            if (!parseFormat(tokens[2], format)) rejected = "invalid_format";
            request.request.format = static_cast<Ess::SerialFormatCode>(format);
        } else rejected = "invalid_field";
        const bool address = request.request.field == Ess::CommunicationField::ADDRESS;
        NamedFact facts[] = {{"stationary", &request.stationary, true}, {"effects", &request.effects, true},
                             {"route-back", &request.routeBack, true}, {"dip-off", &request.dipOff, address}};
        if (!rejected) rejected = parseNamedFacts(tokens + 3, count - 3, facts, 4, named);
        if (!rejected && !address && request.dipOff) { rejected = "fact_not_applicable"; named = "dip-off"; }
    } else rejected = "invalid_arguments";
    if (rejected) { qualificationReply(id, command, rejected, named ? "fact" : nullptr, named); return; }
    CommunicationFactsView view;
    const QualificationReply reply = host_.communicationFacts(host_.context, request, view);
    if (reply.result != Action::OK) {
        qualificationReply(id, command, reply.reason ? reply.reason : actionName(reply.result), nullptr, nullptr); return;
    }
    if (request.action != FactsAction::INSPECT) { qualificationReply(id, command, "done", nullptr, nullptr, true); return; }
    const auto& f = view.facts;
    const uint16_t value = f.request.field == Ess::CommunicationField::ADDRESS ? f.request.address :
        f.request.field == Ess::CommunicationField::BAUD ? static_cast<uint16_t>(f.request.baud) : static_cast<uint16_t>(f.request.format);
    std::size_t used = 0;
    if (!append(output_, sizeof(output_), used,
        "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"ok\":true,\"result\":\"done\",\"present\":%s,\"validity\":\"%s\",\"field\":\"%s\",\"register\":%u,\"value\":%u,\"address\":%u,\"target\":%lu,\"generation\":%lu,\"binding_generation\":%lu,\"configuration_generation\":%lu,\"serial_generation\":%lu,\"installed_us\":%llu,\"now_us\":%llu,\"maximum_age_us\":%llu,\"stationary\":%s,\"effects\":%s,\"route_back\":%s,\"dip_off\":%s,\"bus_traffic\":false}",
        static_cast<unsigned long>(id), command, boolean(f.present), factsValidityName(view.validity),
        f.present ? communicationField(f.request.field) : "none", f.present ? 0x0013u + static_cast<unsigned>(f.request.field) : 0u,
        f.present ? value : 0u, f.target.address, static_cast<unsigned long>(f.target.id), static_cast<unsigned long>(f.target.generation),
        static_cast<unsigned long>(f.bindingGeneration), static_cast<unsigned long>(f.configurationGeneration),
        static_cast<unsigned long>(f.serialGeneration), static_cast<unsigned long long>(f.installedUs),
        static_cast<unsigned long long>(view.nowUs), static_cast<unsigned long long>(COMMISSIONING_FACTS_MAX_AGE_US),
        boolean(f.stationary), boolean(f.effects), boolean(f.routeBack), boolean(f.dipOff))) {
        error(id, command, "output_full"); return;
    }
    emit();
}
void Console::persistenceFactsRoute(uint32_t id, const char* const* tokens, std::size_t count) noexcept {
    const char* verb = count ? tokens[0] : "";
    const char* command = !std::strcmp(verb, "install") ? "persistence-qualification-install" :
        !std::strcmp(verb, "revoke") ? "persistence-qualification-revoke" : "persistence-qualification-inspect";
    if (!host_.persistenceFacts) { error(id, command, "unavailable"); return; }
    PersistenceFactsCommand request;
    const char* rejected = nullptr;
    const char* named = nullptr;
    if (count == 1 && !std::strcmp(verb, "inspect")) request.action = FactsAction::INSPECT;
    else if (count == 1 && !std::strcmp(verb, "revoke")) request.action = FactsAction::REVOKE;
    else if (count >= 2 && !std::strcmp(verb, "install")) {
        request.action = FactsAction::INSTALL;
        if (!std::strcmp(tokens[1], "save")) request.kind = Ess::PersistenceKind::SAVE;
        else if (!std::strcmp(tokens[1], "factory-restore")) request.kind = Ess::PersistenceKind::FACTORY_RESTORE;
        else rejected = "invalid_kind";
        // `backup TOKEN` is one fact with its value; take it out before the names.
        const char* names[8] = {};
        std::size_t nameCount = 0;
        bool backup = false;
        for (std::size_t i = 2; !rejected && i < count; ++i) {
            if (!std::strcmp(tokens[i], "backup")) {
                if (backup) { rejected = "duplicate_fact"; named = "backup"; }
                else if (i + 1 == count || !hexToken(tokens[i + 1], request.backupToken)) rejected = "invalid_token";
                backup = true; ++i;
            } else if (nameCount == sizeof(names) / sizeof(names[0])) rejected = "invalid_arguments";
            else names[nameCount++] = tokens[i];
        }
        NamedFact facts[] = {{"stationary", &request.stationary, true}, {"effects", &request.effects, true},
                             {"route-back", &request.routeBack, true}, {"complete-backup", &request.completeBackup, false}};
        if (!rejected) rejected = parseNamedFacts(names, nameCount, facts, 4, named);
        if (!rejected && !backup) { rejected = "missing_fact"; named = "backup"; }
        if (!rejected && request.completeBackup && request.kind != Ess::PersistenceKind::FACTORY_RESTORE) {
            rejected = "fact_not_applicable"; named = "complete-backup";
        }
    } else rejected = "invalid_arguments";
    if (rejected) { qualificationReply(id, command, rejected, named ? "fact" : nullptr, named); return; }
    PersistenceFactsView view;
    const QualificationReply reply = host_.persistenceFacts(host_.context, request, view);
    if (reply.result != Action::OK) {
        qualificationReply(id, command, reply.reason ? reply.reason : actionName(reply.result), nullptr, nullptr); return;
    }
    if (request.action != FactsAction::INSPECT) { qualificationReply(id, command, "done", nullptr, nullptr, true); return; }
    const auto& f = view.facts;
    std::size_t used = 0;
    if (!append(output_, sizeof(output_), used,
        "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"ok\":true,\"result\":\"done\",\"present\":%s,\"validity\":\"%s\",\"kind\":\"%s\",\"address\":%u,\"target\":%lu,\"generation\":%lu,\"binding_generation\":%lu,\"configuration_generation\":%lu,\"serial_generation\":%lu,\"installed_us\":%llu,\"now_us\":%llu,\"maximum_age_us\":%llu,\"stationary\":%s,\"effects\":%s,\"route_back\":%s,\"complete_backup\":%s,\"backup_token\":\"%08lx\",\"bus_traffic\":false}",
        static_cast<unsigned long>(id), command, boolean(f.present), factsValidityName(view.validity),
        f.present ? persistenceKind(f.kind) : "none", f.target.address, static_cast<unsigned long>(f.target.id),
        static_cast<unsigned long>(f.target.generation), static_cast<unsigned long>(f.bindingGeneration),
        static_cast<unsigned long>(f.configurationGeneration), static_cast<unsigned long>(f.serialGeneration),
        static_cast<unsigned long long>(f.installedUs), static_cast<unsigned long long>(view.nowUs),
        static_cast<unsigned long long>(COMMISSIONING_FACTS_MAX_AGE_US), boolean(f.stationary), boolean(f.effects),
        boolean(f.routeBack), boolean(f.completeBackup), static_cast<unsigned long>(f.backupToken))) {
        error(id, command, "output_full"); return;
    }
    emit();
}
void Console::nodeRoute(uint32_t id, const char* const* tokens, std::size_t count) noexcept {
    // persistence node record | restore WORD SOURCE dip-observed | inspect
    const char* command = "persistence-node";
    if (!host_.persistenceNode) { error(id, command, "unavailable"); return; }
    NodeCommand request;
    uint32_t word = 0, source = 0;
    if (count == 1 && !std::strcmp(tokens[0], "inspect")) request.kind = NodeCommandKind::INSPECT;
    else if (count == 1 && !std::strcmp(tokens[0], "record")) request.kind = NodeCommandKind::RECORD;
    else if (count == 3 && !std::strcmp(tokens[0], "restore") && number(tokens[1], word) && word <= 255 &&
             number(tokens[2], source) && source) {
        request.kind = NodeCommandKind::RESTORE; request.word = static_cast<uint16_t>(word); request.source = source;
    } else if (count == 4 && !std::strcmp(tokens[0], "restore") && !std::strcmp(tokens[3], "dip-observed") &&
               number(tokens[1], word) && word <= 255 && number(tokens[2], source) && source) {
        request.kind = NodeCommandKind::RESTORE; request.word = static_cast<uint16_t>(word); request.source = source;
        request.dipObserved = true;
    } else { error(id, command, "invalid_arguments"); return; }
    NodeView v;
    const QualificationReply reply = host_.persistenceNode(host_.context, request, v);
    const auto& r = v.record;
    const auto& n = v.restore;
    std::size_t used = 0;
    const bool fits = append(output_, sizeof(output_), used,
        "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"ok\":%s,\"result\":\"%s\",\"request\":\"%s\",\"pending\":%s,\"operation_id\":%lu,\"error\":\"%s\",\"record\":{\"present\":%s,\"address\":%u,\"target\":%lu,\"word\":%u,\"source\":%lu,\"recorded_us\":%llu},\"restore\":{\"address\":%u,\"word\":%u,\"previous\":%u,\"source\":%lu,\"snapshot_operation_id\":%lu,\"attempted\":%s,\"execution\":\"%s\",\"readback_known\":%s,\"readback\":%u,\"ok\":%s}",
        static_cast<unsigned long>(id), command, boolean(reply.result == Action::OK),
        reply.result == Action::OK ? "done" : reply.reason ? reply.reason : actionName(reply.result),
        nodeKindName(request.kind), boolean(v.pending), static_cast<unsigned long>(v.operationId), v.error,
        boolean(r.present), r.address, static_cast<unsigned long>(r.targetId), r.word, static_cast<unsigned long>(r.source),
        static_cast<unsigned long long>(r.recordedUs), n.target.address, n.word, n.previous, static_cast<unsigned long>(n.source),
        static_cast<unsigned long>(n.snapshotOperationId), boolean(n.attempted), executionName(n.execution),
        boolean(n.readbackKnown), n.readback, boolean(n.ok)) &&
        writeEvidence(output_, sizeof(output_), used, "write_evidence", v.writeEvidence) &&
        writeEvidence(output_, sizeof(output_), used, "read_evidence", v.readEvidence) &&
        append(output_, sizeof(output_), used, "}");
    if (!fits) { error(id, command, "output_full"); return; }
    emit();
}
// The selected axis address; the snapshot copy stays in this frame, not the caller's.
uint8_t Console::selectedAddress() const noexcept {
    Snapshot snapshot;
    if (host_.snapshot) host_.snapshot(host_.context, snapshot);
    return snapshot.address;
}
bool Console::trailingAddress(uint32_t id, const char* command, const char* profile, char** args,
                              std::size_t count, std::size_t next, uint32_t& address) noexcept {
    address = count == next ? selectedAddress() : 0;
    if (count > next + 1 || (count > next && !ConsoleNumbers::number(args[next], address)) || !address || address > 247) {
        error(id, command, "invalid_address", profile); return false;
    }
    return true;
}
void Console::dispatch(std::size_t tokenLimit) noexcept {
    char* tokens[LC57_TOKEN_CAPACITY] = {};
    std::size_t count = 0;
    char* next = line_;
    while (*next) {
        while (*next == ' ' || *next == '\t') ++next;
        if (!*next) break;
        if (count == tokenLimit) { error(0, "input", "too_many_arguments"); return; }
        tokens[count++] = next;
        while (*next && *next != ' ' && *next != '\t') ++next;
        if (*next) *next++ = '\0';
    }
    if (!count) return;
    while (outstanding(nextId_)) if (++nextId_ == 0) nextId_ = 1;
    uint32_t id = nextId_;
    if (++nextId_ == 0) nextId_ = 1;
    std::size_t first = 0;
    if (tokens[0][0] == '@') {
        if (!number(tokens[0] + 1, id) || id == 0) { error(0, "input", "invalid_id"); return; }
        first = 1;
        if (count == first) { error(id, "input", "missing_command"); return; }
    }
    if (outstanding(id)) { error(id, "input", "duplicate_id"); return; }
    const Entry* entry = find(tokens[first]);
    if (entry) { syntax_=helpText(*entry, host_).syntax; helpCommand_=entry->name; }
    const char* capability = tokens[first];
    if (std::strcmp(capability, "jog") == 0 || std::strcmp(capability, "torque") == 0 ||
        std::strcmp(capability, "current") == 0 || std::strcmp(capability, "velocity-update") == 0) {
        error(id, capability, "unsupported"); return;
    }
    if (!entry) { error(id, "unknown", "unknown_command"); return; }
    if (entry->command == Command::IO && count > first + 1 && !std::strcmp(tokens[first + 1], "qualification")) {
        ioQualificationRoute(id, tokens + first + 2, count - first - 2); return;
    }
    if (entry->command == Command::TL57) { tl57Route(id, tokens + first + 1, count - first - 1); return; }
    if (entry->command == Command::LC57) { lc57Route(id, tokens + first + 1, count - first - 1); return; }
    if (entry->command == Command::DISCOVER) { discoverRoute(id, tokens, first, count); return; }
    if (entry->command == Command::PROFILE && count >= first + 2 && !std::strcmp(tokens[first+1], "list")) { profileListRoute(id, tokens, first, count); return; }
    if (entry->command == Command::DEBUG) { debugRoute(id, tokens, first, count); return; }
    if (entry->command == Command::POSITION_CLEAR && count == first + 2 &&
        !std::strcmp(tokens[first + 1], "qualification")) { positionClearFactsRoute(id, tokens, first, count); return; }
    if ((entry->command == Command::HOME || entry->command == Command::VELOCITY || entry->command == Command::POSITION_CLEAR) &&
        count > first + 2 && !std::strcmp(tokens[first + 1], "qualification")) { motionQualificationRoute(id, tokens, first, count); return; }
    if (entry->command == Command::TARGET_PAIR) { targetPairRoute(id, tokens + first + 1, count - first - 1); return; }
    if (entry->command == Command::MOTION_PROFILE) { motionProfileRoute(id, tokens, first, count); return; }
    if (entry->command == Command::HOST) { hostRoute(id, tokens, first, count); return; }
    if (entry->command == Command::PERSISTENCE && count > first + 1 && (!std::strcmp(tokens[first + 1], "qualification") ||
        !std::strcmp(tokens[first + 1], "node"))) { persistenceSubcommandRoute(id, tokens, first, count); return; }
    if (entry->command == Command::COMMUNICATION && count > first + 1 && !std::strcmp(tokens[first + 1], "qualification")) { communicationQualificationRoute(id, tokens, first, count); return; }
    if (entry->command == Command::PERSISTENCE) { persistenceRoute(id, tokens, first, count); return; }
    if (entry->command == Command::COMMUNICATION) { communicationRoute(id, tokens, first, count); return; }
    if (entry->command == Command::DRIVER && count > first + 1 && std::strcmp(tokens[first + 1], "experiment") == 0) { driverExperimentRoute(id, tokens, first, count); return; }
    if (entry->command == Command::VELOCITY && count > first + 1 && std::strcmp(tokens[first + 1], "jog") == 0) { velocityJogRoute(id, tokens, first, count); return; }
    if (entry->command == Command::VELOCITY && count > first + 1 && std::strcmp(tokens[first + 1], "limits") == 0) { velocityLimitsRoute(id, tokens, first, count); return; }
    if (entry->command == Command::TUNING && count > first + 1 && std::strcmp(tokens[first + 1], "candidates") == 0) { candidatesRoute(id, tokens, first, count); return; }
    if ((entry->command == Command::HOME || entry->command == Command::VELOCITY) &&
        count > first + 1 && std::strcmp(tokens[first + 1], "restore") == 0) { restoreRoute(id, tokens, first, count); return; }
    if ((entry->command == Command::HOME || entry->command == Command::VELOCITY) &&
        count > first + 1 && std::strcmp(tokens[first + 1], "read") == 0) { parameterReadRoute(id, tokens, first, count); return; }
    if (entry->command == Command::HOME) { homeRoute(id, tokens, first, count); return; }
    const bool simpleSubdivision = entry->command == Command::SUBDIVISION;
    const bool nativeDriver = entry->command == Command::DRIVER;
    const bool nativeIo = entry->command == Command::IO;
    const bool nativeSegment = entry->command == Command::SEGMENT;
    const bool nativeControl = entry->command == Command::CONTROL;
    const bool nativeTuning = entry->command == Command::TUNING;
    if (nativeDriver || nativeIo || nativeSegment || nativeControl || nativeTuning ||
        (simpleSubdivision && count >= first + 2 && !std::strcmp(tokens[first + 1], "options"))) { nativeRoute(id, tokens, first, count); return; }
    if (entry->command == Command::VELOCITY) { velocityRoute(id, tokens, first, count); return; }
    if (entry->command == Command::MOVE_BY || entry->command == Command::MOVE_TO ||
        entry->command == Command::SPEED || entry->command == Command::ACCEL ||
        entry->command == Command::DECEL || entry->command == Command::MOTION || entry->command == Command::STEPS_PER_TURN || entry->command == Command::SETTINGS || simpleSubdivision) { simpleMotionRoute(id, tokens, first, count); return; }
    if (entry->command == Command::POSITION && count > first + 1 && std::strcmp(tokens[first + 1], "limits") == 0) { positionLimitsRoute(id, tokens, first, count); return; }
    if (entry->command == Command::POSITION) { positionRoute(id, tokens, first, count); return; }
    if (entry->command == Command::MOVE) { moveRoute(id, tokens, first, count); return; }
    if (entry->command == Command::MOTOR_RELEASE && count > first + 1 &&
        std::strcmp(tokens[first + 1], "after-stop") == 0) { releaseAfterStopRoute(id, tokens, first, count); return; }
    if (entry->command == Command::ENABLE || entry->command == Command::MOTOR_RELEASE || entry->command == Command::ALARM_CLEAR ||
        entry->command == Command::POSITION_CLEAR || entry->command == Command::STOP) { actionRoute(id, tokens, first, count); return; }
    if (entry->command == Command::GROUP) { group(id, tokens + first + 1, count - first - 1); return; }
    if (entry->command == Command::BROADCAST) { broadcastRoute(id, tokens, first, count); return; }
    if (entry->command == Command::UNCONFIRMED) { unconfirmedRoute(id, tokens, first, count); return; }
    if (entry->command == Command::USEADDR) { useaddrRoute(id, tokens, first, count); return; }
    if (entry->command == Command::WIRING) { wiringRoute(id, tokens, first, count); return; }
    if (entry->command == Command::BENCH) { benchRoute(id, tokens, first, count); return; }
    // Cancellation, monitor off and the validated stop path above remain responsive.
    const bool monitorOff = entry->command == Command::MONITOR && count == first + 2 && std::strcmp(tokens[first + 1], "off") == 0;
    if (outputPending() && entry->command != Command::CANCEL && !monitorOff) { ++inputDropped_; return; }
    if (entry->command == Command::ARM || entry->command == Command::DISARM) { armRoute(id, tokens, first, count); return; }
    if (entry->command == Command::AXIS || entry->command == Command::PREPARE) { axisRoute(id, tokens, first, count); return; }
    if (entry->command == Command::PROFILE) { error(id, "profile", "invalid_arguments"); return; }
    genericRoute(id, tokens, first, count);
}
void Console::motionQualificationRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    const Entry* entry = find(tokens[first]);
    if (outputPending()) { ++inputDropped_; return; }
    qualificationRoute(id, entry->command == Command::HOME ? QualificationRoute::HOME : entry->command == Command::VELOCITY ?
        QualificationRoute::VELOCITY : QualificationRoute::POSITION_CLEAR, tokens + first + 2, count - first - 2);
    return;
}
void Console::persistenceSubcommandRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    if (outputPending()) { ++inputDropped_; return; }
    const char* sub = tokens[first + 1];
    if (!std::strcmp(sub, "qualification")) persistenceFactsRoute(id, tokens + first + 2, count - first - 2);
    else nodeRoute(id, tokens + first + 2, count - first - 2);
}
void Console::communicationQualificationRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    if (outputPending()) { ++inputDropped_; return; }
    communicationFactsRoute(id, tokens + first + 2, count - first - 2); return;
}
void Console::driverExperimentRoute(uint32_t id, char**, std::size_t, std::size_t) noexcept {
    // The wired bench 10 PT pair experiment was removed when wired bench 13
    // promoted the PT target pairs (`segment position N set target VALUE`).
    // Every form is refused before any traffic.
    if (outputPending()) { ++inputDropped_; return; }
    error(id, "driver-experiment", "unsupported");
    return;
}
void Console::armRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    const Entry* entry = find(tokens[first]);
    if (!host_.inputStart) { error(id, entry->name, "unavailable"); return; }
    const std::size_t args = count - first - 1;
    InputStartCommand request;
    const auto terminal = [](const char* text, uint8_t& value) {
        if (std::strlen(text) != 2 || text[0] != 'x' || text[1] < '0' || text[1] > '3') return false;
        value = static_cast<uint8_t>(text[1] - '0'); return true;
    };
    // One poll-ms N or window-ms N option at tokens[i], each at most once per arm;
    // false for any other token. Advances i past the value.
    bool poll = false, window = false;
    const auto timing = [&](std::size_t& i) -> bool {
        if (!std::strcmp(tokens[i], "poll-ms") && !poll && i + 1 < count)
            return (poll = true) && number(tokens[++i], request.pollMs) &&
                request.pollMs >= INPUT_START_MIN_POLL_MS && request.pollMs <= INPUT_START_MAX_POLL_MS;
        if (!std::strcmp(tokens[i], "window-ms") && !window && i + 1 < count)
            return (window = true) && number(tokens[++i], request.windowMs) &&
                request.windowMs >= INPUT_START_MIN_WINDOW_MS && request.windowMs <= INPUT_START_MAX_WINDOW_MS;
        return false;
    };
    bool valid = true;
    const char* name = entry->name; // Reply names follow the harness: arm-position, arm-trigger, ...
    if (entry->command == Command::DISARM) {
        request.kind = InputStartCommandKind::DISARM;
        valid = args == 1 && number(tokens[first + 1], request.operationId) && request.operationId;
    } else if (!args) valid = false;
    else {
        const char* verb = tokens[first + 1];
        if (!std::strcmp(verb, "inspect")) {
            request.kind = InputStartCommandKind::INSPECT; name = "arm-inspect";
            valid = args == 2 && number(tokens[first + 2], request.operationId) && request.operationId;
        } else if (!std::strcmp(verb, "trigger")) {
            request.kind = InputStartCommandKind::TRIGGER; name = "arm-trigger";
            valid = args == 4 && number(tokens[first + 2], request.operationId) && request.operationId &&
                BenchIo::outputIndex(tokens[first + 3], request.output) && number(tokens[first + 4], request.widthMs);
        } else if (!std::strcmp(verb, "segment")) {
            // Wired bench 13: arm segment xN relative|absolute RECORD [pin3|pt2-deadman] [group] [poll-ms N]
            // [window-ms N]; pin3 is the default (wired bench 21).
            request.kind = InputStartCommandKind::ARM; request.armKind = InputStartKind::SEGMENT; name = "arm-segment";
            uint32_t record = 0;
            const char* form = args >= 4 ? tokens[first + 3] : "";
            valid = args >= 4 && terminal(tokens[first + 2], request.terminal) && number(tokens[first + 4], record) &&
                record >= 1 && record <= 16;
            request.record = static_cast<uint8_t>(record);
            if (!std::strcmp(form, "relative")) request.form = InputStartArmForm::RELATIVE;
            else if (!std::strcmp(form, "absolute")) request.form = InputStartArmForm::ABSOLUTE;
            else valid = false;
            for (std::size_t i = first + 5; valid && i < count; ++i) {
                if (!std::strcmp(tokens[i], "group") && !request.group) request.group = true;
                else if (!std::strcmp(tokens[i], "pin3") && request.layout == InputStartLayout::NONE) request.layout = InputStartLayout::PIN3;
                else if (!std::strcmp(tokens[i], "pt2-deadman") && request.layout == InputStartLayout::NONE)
                    request.layout = InputStartLayout::PT2_DEADMAN;
                else valid = timing(i);
            }
        } else if (!std::strcmp(verb, "home")) {
            // Staging is not delivered; the application refuses before any traffic.
            request.kind = InputStartCommandKind::ARM; request.armKind = InputStartKind::HOME; name = "arm-home";
            valid = args == 2 && terminal(tokens[first + 2], request.terminal);
        } else if (!std::strcmp(verb, "velocity") || !std::strcmp(verb, "pv")) {
            // Wired bench 14: arm velocity xN | arm pv xN RECORD pin3|pv2-deadman|pv-pt-mix [group],
            // then [poll-ms N] [window-ms N]. Velocity has no group form.
            request.kind = InputStartCommandKind::ARM;
            const bool pv = !std::strcmp(verb, "pv");
            request.armKind = pv ? InputStartKind::PV : InputStartKind::VELOCITY;
            name = pv ? "arm-pv" : "arm-velocity";
            std::size_t next = first + 3;
            valid = args >= 2 && terminal(tokens[first + 2], request.terminal);
            if (valid && pv) {
                uint32_t record = 0;
                valid = args >= 4 && number(tokens[first + 3], record) && record >= 1 && record <= 16;
                request.record = static_cast<uint8_t>(record);
                const char* layout = args >= 4 ? tokens[first + 4] : "";
                if (!std::strcmp(layout, "pin3")) request.layout = InputStartLayout::PIN3;
                else if (!std::strcmp(layout, "pv2-deadman")) request.layout = InputStartLayout::PV2_DEADMAN;
                else if (!std::strcmp(layout, "pv-pt-mix")) request.layout = InputStartLayout::PV_PT_MIX;
                else valid = false;
                next = first + 5;
            }
            for (std::size_t i = next; valid && i < count; ++i) {
                if (pv && !std::strcmp(tokens[i], "group") && !request.group) request.group = true;
                else valid = timing(i);
            }
        } else if (!std::strcmp(verb, "position")) {
            request.kind = InputStartCommandKind::ARM; name = "arm-position";
            uint32_t speed = 0;
            const char* form = args >= 5 ? tokens[first + 3] : "";
            valid = args >= 5 && terminal(tokens[first + 2], request.terminal) &&
                nativeTarget(tokens[first + 4], request.value) && number(tokens[first + 5], speed) && speed >= 1 && speed <= 3000;
            request.speedRpm = static_cast<uint16_t>(speed);
            if (!std::strcmp(form, "relative")) request.form = InputStartArmForm::RELATIVE;
            else if (!std::strcmp(form, "absolute")) request.form = InputStartArmForm::ABSOLUTE;
            else if (!std::strcmp(form, "absolute-by")) request.form = InputStartArmForm::ABSOLUTE_BY;
            else valid = false;
            for (std::size_t i = first + 6; valid && i < count; ++i) {
                if (!std::strcmp(tokens[i], "group") && !request.group && request.form != InputStartArmForm::ABSOLUTE)
                    request.group = true;
                else valid = timing(i);
            }
        } else valid = false;
    }
    if (!valid) { error(id, name, "invalid_arguments"); return; }
    inputStart(id, name, request);
    return;
}
void Console::motionProfileRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    if (outputPending()) { ++inputDropped_; return; }
    if (count >= first + 2 && !std::strcmp(tokens[first + 1], "stage")) {
        const char* command = "motion-profile-stage";
        if (!host_.stageProfile) { error(id, command, "unavailable"); return; }
        if (count != first + 9 && count != first + 11) { error(id, command, "invalid_arguments"); return; }
        ProfileCandidate candidate;
        uint32_t values[9] = {};
        for (std::size_t i = 0; i < count - first - 2; ++i)
            if (!number(tokens[first + 2 + i], values[i]) || values[i] > 65535) {
                error(id, command, "invalid_arguments"); return;
            }
        if (values[5] > 1 || !values[6] || values[6] > 247) { error(id, command, "invalid_arguments"); return; }
        for (std::size_t i = 0; i < 5; ++i) candidate.words[i] = static_cast<uint16_t>(values[i]);
        candidate.wordOrder = static_cast<Ess::WordOrder>(values[5]); candidate.address = static_cast<uint8_t>(values[6]);
        candidate.identitySpecified = count == first + 11;
        candidate.model = static_cast<uint16_t>(values[7]); candidate.firmware = static_cast<uint16_t>(values[8]);
        startTracked(id, command, candidate.address, [&](uint32_t& operationId) {
            return host_.stageProfile(host_.context, id, candidate, operationId);
        });
        return;
    }
    if (count >= first + 3 && !std::strcmp(tokens[first + 1], "start-speed") && !std::strcmp(tokens[first + 2], "relation")) {
        qualificationRoute(id, QualificationRoute::START_SPEED_RELATION, tokens + first + 3, count - first - 3);
        return;
    }
    if (count >= first + 2 && !std::strcmp(tokens[first + 1], "start-speed")) {
        const char* command = "motion-profile-start-speed";
        if (!host_.startDriver || !host_.snapshot) { error(id, command, "unavailable"); return; }
        uint32_t native = 0;
        Ess::DriverRequest request;
        if (count != first + 3 || !number(tokens[first + 2], native) ||
            !Ess::preparePositionStartSpeed(request, native)) { error(id, command, "invalid_arguments"); return; }
        const uint8_t selected = selectedAddress();
        startTracked(id, command, selected, [&](uint32_t& operationId) {
            return host_.startDriver(host_.context, id, selected, Ess::DriverKind::UPDATE, request, operationId);
        });
        return;
    }
    if (!host_.motionProfile) { error(id, "motion-profile", "unavailable"); return; }
    if (count != first + 2) { error(id, "motion-profile", "invalid_arguments"); return; }
    MotionProfileCommand command;
    if (!std::strcmp(tokens[first + 1], "inspect")) command = MotionProfileCommand::INSPECT;
    else if (!std::strcmp(tokens[first + 1], "read")) command = MotionProfileCommand::SNAPSHOT;
    else if (!std::strcmp(tokens[first + 1], "restore")) command = MotionProfileCommand::RESTORE;
    else if (!std::strcmp(tokens[first + 1], "forget")) command = MotionProfileCommand::FORGET;
    else { error(id, "motion-profile", "invalid_arguments"); return; }
    MotionProfileView v;
    const Action result = host_.motionProfile(host_.context, command, v);
    char tx[39], rx[129], write[17], writeTx[39];
    hex(v.tx,v.txLength,tx,sizeof(tx)); hex(v.rx,v.rxLength,rx,sizeof(rx));
    hex(v.writeReply,v.writeReplyLength,write,sizeof(write)); hex(v.writeTx,v.writeTxLength,writeTx,sizeof(writeTx));
    std::size_t used=0;
    // Only the last append closes the object.
    if (append(output_,sizeof(output_),used,
        "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"motion-profile\",\"ok\":%s,\"result\":\"%s\",\"pending\":%s,\"saved\":%s,\"restored\":%s,\"session_ok\":%s,\"phase\":%u,\"address\":%u,\"configuration_generation\":%lu,\"serial_generation\":%lu,\"original\":[%u,%u,%u,%u,%u,%u],\"current\":[%u,%u,%u,%u,%u,%u],\"tx_hex\":\"%s\",\"rx_hex\":\"%s\",\"write_reply_hex\":\"%s\",\"tx_accepted\":%llu,\"closure_qualified\":%s,\"closure_earliest_us\":%llu,\"closure_latest_us\":%llu,\"execution_unknown\":%s,\"error\":\"%s\"",
        static_cast<unsigned long>(id),boolean(result==Action::OK),actionName(result),boolean(v.pending),boolean(v.saved),boolean(v.restored),boolean(v.ok),static_cast<unsigned>(v.phase),v.address,
        static_cast<unsigned long>(v.generation),static_cast<unsigned long>(v.serialGeneration),
        v.original[0],v.original[1],v.original[2],v.original[3],v.original[4],v.original[5],
        v.current[0],v.current[1],v.current[2],v.current[3],v.current[4],v.current[5],tx,rx,write,
        static_cast<unsigned long long>(v.txAccepted),boolean(v.closureQualified),static_cast<unsigned long long>(v.closureEarliestUs),static_cast<unsigned long long>(v.closureLatestUs),boolean(v.executionUnknown),v.error) &&
        append(output_,sizeof(output_),used,",\"request\":\"%s\",\"tx_complete\":%s,\"write_tx_complete\":%s,\"deadline_us\":%llu,\"delivered_us\":%llu,\"write_tx_hex\":\"%s\",\"write_tx_accepted\":%llu,\"write_closure_qualified\":%s,\"write_closure_earliest_us\":%llu,\"write_closure_latest_us\":%llu,\"write_delivered_us\":%llu,\"write_execution_unknown\":%s",
            tokens[first+1],boolean(v.txComplete),boolean(v.writeTxComplete),static_cast<unsigned long long>(v.deadlineUs),static_cast<unsigned long long>(v.deliveredUs),writeTx,static_cast<unsigned long long>(v.writeTxAccepted),boolean(v.writeQualified),static_cast<unsigned long long>(v.writeEarliestUs),static_cast<unsigned long long>(v.writeLatestUs),static_cast<unsigned long long>(v.writeDeliveredUs),boolean(v.writeExecutionUnknown)) &&
        append(output_,sizeof(output_),used,",\"binding_generation\":%lu,\"start_speed_relation_required\":%s,\"start_speed_relation_valid\":%s,\"relation_qualified_us\":%llu",
            static_cast<unsigned long>(v.bindingGeneration),boolean(v.startSpeedRelationRequired),boolean(v.startSpeedRelationValid),
            static_cast<unsigned long long>(v.relationQualifiedUs)) &&
        append(output_,sizeof(output_),used,",\"restore_unsettled\":%s,\"write_deadline_us\":%llu,\"write_configuration_generation\":%lu,\"write_serial_generation\":%lu,\"write_binding_generation\":%lu}",
            boolean(v.restoreUnsettled),static_cast<unsigned long long>(v.writeDeadlineUs),static_cast<unsigned long>(v.writeConfigurationGeneration),
            static_cast<unsigned long>(v.writeSerialGeneration),static_cast<unsigned long>(v.writeBindingGeneration))) emit();
    else error(id,"motion-profile","output_capacity");
}
void Console::velocityJogRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    // Wired bench 14: velocity jog set SPEED ACCEL DECEL | velocity jog inspect.
    if (outputPending()) { ++inputDropped_; return; }
    const char* command = "velocity-jog";
    if (count == first + 3 && !std::strcmp(tokens[first + 2], "inspect")) { parameterWrite(id, command, nullptr); return; }
    uint32_t acceleration = 0, deceleration = 0, magnitude = 0;
    const char* text = count == first + 6 ? tokens[first + 3] : "";
    const bool negative = *text == '-';
    if (count != first + 6 || std::strcmp(tokens[first + 2], "set") != 0 || !number(negative ? text + 1 : text, magnitude) ||
        magnitude > 3000 || !number(tokens[first + 4], acceleration) || !number(tokens[first + 5], deceleration) ||
        acceleration > 2000 || deceleration > 2000) { error(id, command, "invalid_arguments"); return; }
    const int32_t speed = negative ? -static_cast<int32_t>(magnitude) : static_cast<int32_t>(magnitude);
    ParameterWriteRequest request;
    request.kind = ParameterWriteKind::VELOCITY_SET;
    request.words[0] = static_cast<uint16_t>(static_cast<int16_t>(speed));
    request.words[1] = static_cast<uint16_t>(acceleration); request.words[2] = static_cast<uint16_t>(deceleration);
    parameterWrite(id, command, &request);
    return;
}
void Console::velocityLimitsRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    // Wired bench 14 (D6): velocity limits [qualify RPM ACCEL DECEL SUBDIVISION DURATION_MS normal|fast | raise | reset].
    if (outputPending()) { ++inputDropped_; return; }
    if (!host_.velocityLimits) { error(id, "velocity-limits", "unavailable"); return; }
    VelocityLimitsCommand request;
    const char* verb = count > first + 2 ? tokens[first + 2] : "";
    bool valid = true;
    if (count == first + 2) request.kind = VelocityLimitsCommandKind::SHOW;
    else if (!std::strcmp(verb, "raise")) { request.kind = VelocityLimitsCommandKind::RAISE; valid = count == first + 3; }
    else if (!std::strcmp(verb, "reset")) { request.kind = VelocityLimitsCommandKind::RESET; valid = count == first + 3; }
    else if (!std::strcmp(verb, "qualify") && count == first + 9) {
        request.kind = VelocityLimitsCommandKind::QUALIFY;
        const char* text = tokens[first + 3];
        const bool negative = *text == '-';
        uint32_t magnitude = 0, acceleration = 0, deceleration = 0, subdivision = 0, duration = 0;
        valid = number(negative ? text + 1 : text, magnitude) && magnitude <= 3000 &&
            number(tokens[first + 4], acceleration) && acceleration <= 0xFFFF && number(tokens[first + 5], deceleration) &&
            deceleration <= 0xFFFF && number(tokens[first + 6], subdivision) && subdivision <= 0xFFFF &&
            number(tokens[first + 7], duration);
        request.cell.rpm = static_cast<int16_t>(negative ? -static_cast<int32_t>(magnitude) : static_cast<int32_t>(magnitude));
        request.cell.accelerationTime = static_cast<uint16_t>(acceleration);
        request.cell.decelerationTime = static_cast<uint16_t>(deceleration);
        request.cell.subdivision = static_cast<uint16_t>(subdivision); request.cell.durationMs = duration;
        if (!std::strcmp(tokens[first + 8], "normal")) request.cell.stop = VelocityStop::NORMAL;
        else if (!std::strcmp(tokens[first + 8], "fast")) request.cell.stop = VelocityStop::FAST;
        else valid = false;
    } else valid = false;
    if (!valid) { error(id, "velocity-limits", "invalid_arguments"); return; }
    velocityLimitsReply(id, request);
    return;
}
void Console::restoreRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    const Entry* entry = find(tokens[first]);
    // home restore SNAPSHOT_ID | home restore inspect (velocity the same):
    // the words of an earlier checked read of the selected axis.
    if (outputPending()) { ++inputDropped_; return; }
    const bool home = entry->command == Command::HOME;
    const char* command = home ? "home-restore" : "velocity-restore";
    if (count != first + 3) { error(id, command, "invalid_arguments"); return; }
    if (!std::strcmp(tokens[first + 2], "inspect")) { parameterWrite(id, command, nullptr); return; }
    uint32_t snapshot = 0;
    if (!number(tokens[first + 2], snapshot) || !snapshot) { error(id, command, "invalid_arguments"); return; }
    ParameterWriteRequest request;
    request.kind = home ? ParameterWriteKind::HOME_RESTORE : ParameterWriteKind::VELOCITY_RESTORE;
    request.snapshotId = snapshot;
    parameterWrite(id, command, &request);
    return;
}
void Console::parameterReadRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    const Entry* entry = find(tokens[first]);
    if (outputPending()) { ++inputDropped_; return; }
    const auto kind = entry->command == Command::HOME ? Ess::ReadKind::HOMING_PARAMETERS : Ess::ReadKind::VELOCITY_PARAMETERS;
    if (count > first + 3) { error(id, readCommandName(kind), "invalid_arguments"); return; }
    parameterRead(id, kind, count == first + 3 ? tokens[first + 2] : nullptr);
    return;
}
void Console::homeRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    if (outputPending()) { ++inputDropped_; return; }
    const std::size_t args = first + 1;
    if (count > args && std::strcmp(tokens[args], "qualification") == 0) {
        if (count != args + 1) { error(id, "home", "invalid_arguments"); return; }
        if (!host_.inspectHomeQualification) { error(id, "home", "unavailable"); return; }
        Ess::HomePrerequisites p; bool valid = false;
        const bool present = host_.inspectHomeQualification(host_.context, p, valid);
        std::size_t used = 0;
        const bool fits = append(output_, sizeof(output_), used,
            "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"home-qualification\",\"ok\":true,\"present\":%s,\"valid\":%s,\"target\":%lu,\"address\":%u,\"generation\":%lu,\"configuration_generation\":%lu,\"method\":%d,\"native_parameters\":[%u,%u,%u],\"qualified_us\":%llu,\"qualification_maximum_age_us\":%llu,\"maximum_age_us\":%llu,\"available_inputs\":%u,\"index_qualified\":%s,\"reference_semantics_qualified\":%s}",
            static_cast<unsigned long>(id), boolean(present), boolean(present && valid),
            static_cast<unsigned long>(p.target.id), p.target.address, static_cast<unsigned long>(p.target.generation),
            static_cast<unsigned long>(p.configurationGeneration), static_cast<int>(p.qualifiedMethod),
            p.qualifiedSearchSpeed, p.qualifiedReturnSpeed, p.qualifiedRampTime,
            static_cast<unsigned long long>(p.qualifiedUs), static_cast<unsigned long long>(p.qualificationMaximumAgeUs),
            static_cast<unsigned long long>(p.maximumAgeUs), p.availableInputs, boolean(p.indexQualified), boolean(p.referenceSemanticsQualified));
        if (!fits) { error(id, "home", "output_full"); return; }
        emit(); return;
    }
    if (count > args && std::strcmp(tokens[args], "auxiliary") == 0) {
        const char* command = "home-auxiliary";
        if (!host_.startDriver || !host_.snapshot) { error(id, command, "unavailable"); return; }
        uint32_t choice = 0; Ess::DriverRequest request;
        if (count != args + 2 || !number(tokens[args + 1], choice) || choice > 11 ||
            !Ess::prepareHomingAuxiliary(request, static_cast<Ess::HomingAuxiliary>(choice))) {
            error(id, command, "invalid_arguments"); return;
        }
        const uint8_t selected = selectedAddress();
        startTracked(id, command, selected, [&](uint32_t& operationId) {
            return host_.startDriver(host_.context, id, selected, Ess::DriverKind::UPDATE, request, operationId);
        });
        return;
    }
    if (count == args + 1 && std::strcmp(tokens[args], "methods") == 0) {
        std::size_t used = 0;
        const bool fits = HomeConsole::formatMethods(output_, sizeof(output_), used, id);
        if (!fits) { error(id, "home", "output_full"); return; }
        emit(); return;
    }
    if (!host_.startHome || !host_.snapshot || !host_.axis) { error(id, "home", "unavailable"); return; }
    Ess::HomeRequest request;
    uint8_t parsedAddress = 0;
    bool explicitAddress = false;
    if (const char* reason = HomeConsole::parse(tokens + args, count - args, request, parsedAddress, explicitAddress)) {
        error(id, "home", reason); return;
    }
    uint32_t address = parsedAddress;
    if (!explicitAddress) address = selectedAddress();
    if (address < 1 || address > 247) { error(id, "home", "invalid_address"); return; }
    AxisCommand query; AxisView axis;
    query.kind = AxisCommandKind::QUERY;
    if (!host_.axis(host_.context, query, axis)) { error(id, "home", "unavailable"); return; }
    request.configurationGeneration = axis.configuration.generation;
    startTracked(id, "home", static_cast<uint8_t>(address), [&](uint32_t& operationId) {
        return host_.startHome(host_.context, id, static_cast<uint8_t>(address), request, operationId);
    });
    return;
}
void Console::nativeRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    const Entry* entry = find(tokens[first]);
    const bool simpleSubdivision = entry->command == Command::SUBDIVISION;
    const bool nativeIo = entry->command == Command::IO;
    const bool nativeSegment = entry->command == Command::SEGMENT;
    const bool nativeControl = entry->command == Command::CONTROL;
    const bool nativeTuning = entry->command == Command::TUNING;
    const char* command = nativeTuning ? "tuning" : nativeControl ? "control" :
        nativeSegment ? "segment" : nativeIo ? "io" : simpleSubdivision ? "subdivision" : "driver";
    if (outputPending()) { ++inputDropped_; return; }
    if (simpleSubdivision) {
        if (count > first + 2) { error(id, command, "invalid_arguments"); return; }
        if (count == first + 2 && !std::strcmp(tokens[first + 1], "options")) {
            if (outputFormat_ == Format::HUMAN) {
                std::snprintf(output_, sizeof(output_),
                    "Subdivision: any integer from 400 to 51200; documented default 1000.\n"
                    "Useful examples: 400, 800, 1000, 1600, 2000, 3200, 6400, 12800, 25600, 51200.\n"
                    "These are examples, not the only allowed values.\n"
                    "Read: subdivision. Set while stopped with one command: subdivision 1600.\n"
                    "Required reads, setting write and readback run automatically.\n"
                    "A checked change updates the host scale and establishes a new zero at the current stationary position. No save or motion is automatic.");
                emit(0, true);
            } else {
                std::snprintf(output_, sizeof(output_),
                    "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"subdivision\",\"ok\":true,\"minimum\":400,\"maximum\":51200,\"default\":1000,\"examples\":[400,800,1000,1600,2000,3200,6400,12800,25600,51200],\"all_integers_in_range\":true,\"device_settings_changed\":false}",
                    static_cast<unsigned long>(id));
                emit();
            }
            return;
        }
    }
    if (!host_.startDriver || !host_.snapshot) { error(id, command, "unavailable"); return; }
    std::size_t next = first + 1;
    if (next >= count) { error(id, command, "invalid_arguments"); return; }
    Ess::DriverRequest request;
    request.group = nativeControl ? Ess::DriverGroup::CONTROL_SETTINGS : nativeIo ? Ess::DriverGroup::IO : Ess::DriverGroup::DRIVE;
    if (nativeTuning) {
        if (count < next+2 || !tuningGroup(tokens[next],request.group)) { error(id,command,"invalid_tuning_group");return; }
        ++next;
    }
    if (nativeSegment) {
        if (count < next + 3) { error(id, command, "invalid_arguments"); return; }
        if (!std::strcmp(tokens[next], "position")) request.group = Ess::DriverGroup::POSITION_SEGMENT;
        else if (!std::strcmp(tokens[next], "speed")) request.group = Ess::DriverGroup::SPEED_SEGMENT;
        else if (!std::strcmp(tokens[next], "start")) request.group = Ess::DriverGroup::SEGMENT_START_SPEED;
        else { error(id, command, "invalid_record_kind"); return; }
        uint32_t index = 0;
        if (!number(tokens[next + 1], index) || index < 1 || index > 16) { error(id, command, "invalid_index"); return; }
        request.segmentIndex = static_cast<uint8_t>(index); next += 2;
    }
    const bool reading = std::strcmp(tokens[next], "read") == 0;
    if (!reading && std::strcmp(tokens[next], "set") != 0) { error(id, command, "invalid_arguments"); return; }
    ++next;
    // An odd trailing token is the optional target; every remaining token
    // must belong to a complete field/value pair before host admission.
    const bool hasAddress = reading ? count == next + 1 : (count - next) % 2 != 0;
    const std::size_t end = count - (hasAddress ? 1 : 0);
    if ((reading && end != next) || (!reading && end == next)) { error(id, command, "invalid_arguments"); return; }
    uint32_t address = 0;
    if (hasAddress && (!number(tokens[end], address) || address < 1 || address > 247)) { error(id, command, "invalid_address"); return; }
    const char* driveFields[] = {"direction", "subdivision", "word-order", "soft-limit", "over-limit", "interruption", "position-mode", "positive-limit", "negative-limit"};
    const char* ioFields[] = {"input-polarity", "x0", "x1", "x2", "x3", "output-polarity", "y0", "y1", "custom"};
    const char* segmentFields[] = {"speed", "acceleration", "deceleration", "target"};
    const char* startFields[] = {"value"};
    const char* controlFields[] = {"algorithm", "encoder-resolution", "maximum-effective-current", "closed-maximum-current", "closed-base-current", "open-maximum-current", "lock-current", "lock-delay"};
    const bool startRecord = request.group == Ess::DriverGroup::SEGMENT_START_SPEED;
    const char* const* fields = nativeControl ? controlFields : nativeSegment ? (startRecord ? startFields : segmentFields) : nativeIo ? ioFields : driveFields;
    const std::size_t fieldCount = nativeTuning ? Ess::tuningFieldCount(request.group) : nativeControl ? 8 : nativeSegment ? (startRecord ? 1 : request.group == Ess::DriverGroup::POSITION_SEGMENT ? 4 : 3) : 9;
    for (; next < end; next += 2) {
        std::size_t field = 0;
        while (field < fieldCount && std::strcmp(tokens[next],nativeTuning?tuningField(request.group,field):fields[field]) != 0) ++field;
        if (field == fieldCount) { error(id, command, "unknown_field"); return; }
        const uint32_t mask = nativeTuning ? 1UL << field : nativeControl ? 1UL << (23 + field) : nativeSegment ? 1UL << (startRecord ? 21 : field == 3 ? 22 : 18 + field) : 1UL << (field + (nativeIo ? 9 : 0));
        if (request.fields & mask) { error(id, command, "duplicate_field"); return; }
        const bool noFunction = nativeIo && std::strcmp(tokens[next + 1], "none") == 0 &&
            ((field >= 1 && field <= 4) || field == 6 || field == 7);
        const char* numberText = noFunction ? "0" : tokens[next + 1];
        if (nativeControl && field == 0) {
            if (!std::strcmp(numberText, "open-loop")) numberText = "1";
            else if (!std::strcmp(numberText, "algorithm-1")) numberText = "2";
        }
        Core::Rational value;
        const char* digit = numberText; if (*digit == '-') ++digit;
        if (!*digit) { error(id, command, "invalid_integer"); return; }
        for (const char* p = digit; *p; ++p) if (*p < '0' || *p > '9') { error(id, command, "invalid_integer"); return; }
        if (!Core::parseExactNumber(numberText, value) || value.denominator != 1 ||
            (!nativeSegment && (nativeTuning || nativeControl || nativeIo || field < 7) && (value.numerator < 0 || value.numerator > 65535))) { error(id, command, "invalid_integer"); return; }
        if (nativeSegment) {
            if (field != 3 && (value.numerator < -2147483648LL || value.numerator > 2147483647LL)) { error(id, command, "invalid_integer"); return; }
            if (!startRecord && (field == 1 || field == 2) && (value.numerator < 0 || value.numerator > 65535)) { error(id, command, "invalid_integer"); return; }
            request.fields |= mask;
            if (startRecord) request.segmentStartSpeed = static_cast<int32_t>(value.numerator);
            else if (field == 0) request.segmentSpeed = static_cast<int32_t>(value.numerator);
            else if (field == 1) request.segmentAcceleration = static_cast<uint16_t>(value.numerator);
            else if (field == 2) request.segmentDeceleration = static_cast<uint16_t>(value.numerator);
            else request.segmentPulseTarget = value.numerator;
            continue;
        }
        const uint16_t word = static_cast<uint16_t>(value.numerator);
        if (nativeTuning) {
            // A word outside the documented range is selected as given: only a
            // D7 exact restore of a pinned read admits it (wired bench 15); the
            // application and the core refuse every other one before TX.
            if (!Ess::prepareTuningValue(request,Ess::tuningParameter(request.group,static_cast<uint8_t>(field)),word)) {
                request.fields |= 1UL << field; request.tuningValues[field] = word;
            }
            continue;
        }
        request.fields |= mask;
        if (nativeControl) {
            switch (field) {
            case 0: request.controlAlgorithm = static_cast<Ess::ControlAlgorithm>(word); break;
            case 1: request.encoderResolution = word; break;
            case 2: request.maximumEffectiveCurrentMa = word; break;
            case 3: request.closedMaximumPercent = word; break;
            case 4: request.closedBasePercent = word; break;
            case 5: request.openMaximumPercent = word; break;
            case 6: request.lockPercent = word; break;
            case 7: request.lockDelayMs = word; break;
            }
            continue;
        }
        if (nativeIo) {
            Core::Status checked;
            if (field >= 1 && field <= 4) checked = Ess::prepareInputFunction(request, static_cast<uint8_t>(field - 1), static_cast<Ess::InputFunction>(word));
            else if (field == 6 || field == 7) checked = Ess::prepareOutputFunction(request, static_cast<uint8_t>(field - 6), static_cast<Ess::OutputFunction>(word));
            else if (field == 0) request.inputPolarity = word;
            else if (field == 5) request.outputPolarity = word;
            else request.customOutput = word;
            if (!checked) { error(id, command, driverAdmissionStatus(checked) == Action::UNRESOLVED ? "unresolved" : "invalid_value"); return; }
            continue;
        }
        switch (field) {
        case 0: request.direction = static_cast<Ess::DefaultDirection>(word); break;
        case 1: request.subdivision = word; break;
        case 2: request.wordOrder = static_cast<Ess::WordOrder>(word); break;
        case 3: request.softLimitEnable = static_cast<Ess::SoftLimitEnable>(word); break;
        case 4: request.overLimitStop = static_cast<Ess::OverLimitStop>(word); break;
        case 5: request.interruption = static_cast<Ess::PvTriggerMode>(word); break;
        case 6: request.positionMode = static_cast<Ess::PositionMode>(word); break;
        case 7: request.positiveLimit = value.numerator; break;
        case 8: request.negativeLimit = value.numerator; break;
        }
    }
    if (!hasAddress) address = selectedAddress();
    if (address < 1 || address > 247) { error(id, command, "invalid_address"); return; }
    startTracked(id, command, static_cast<uint8_t>(address), [&](uint32_t& operationId) {
        return host_.startDriver(host_.context, id, static_cast<uint8_t>(address),
            reading ? Ess::DriverKind::READ : Ess::DriverKind::UPDATE, request, operationId);
    });
    return;
}
void Console::velocityRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    if (outputPending()) { ++inputDropped_; return; }
    const std::size_t args = first + 1;
    if (!host_.startVelocity || !host_.snapshot || !host_.axis) { error(id, "velocity", "unavailable"); return; }
    Core::VelocityRequest request; uint32_t duration = 0;
    if (count < args + 6 || !Core::parseExactNumber(tokens[args], request.value) ||
        !rateUnit(tokens[args + 1], request.unit) || !coordinateFrame(tokens[args + 2], request.frame) ||
        !number(tokens[args + 3], duration) || duration < 1 || duration > VELOCITY_MAX_DURATION_MS) {
        error(id, "velocity", "invalid_arguments"); return;
    }
    request.durationUs = duration * 1000;
    std::size_t stop = args + 5;
    if (std::strcmp(tokens[args + 4], "configured") == 0) request.ramp = Core::VelocityRamp::VERIFIED_CONFIGURED;
    else if (std::strcmp(tokens[args + 4], "accel") == 0) {
        // accel ACC DEC UNIT: positive magnitudes in the request frame; the
        // core maps them to the JOG ramp words.
        Core::Rational acceleration, deceleration;
        if (count < args + 9 || !Core::parseExactNumber(tokens[args + 5], acceleration) ||
            !Core::parseExactNumber(tokens[args + 6], deceleration) ||
            !accelerationUnit(tokens[args + 7], request.accelerationUnit) ||
            acceleration.numerator <= 0 || deceleration.numerator <= 0) { error(id, "velocity", "invalid_arguments"); return; }
        request.ramp = Core::VelocityRamp::ACCELERATION; request.decelerationUnit = request.accelerationUnit;
        request.acceleration = static_cast<double>(acceleration.numerator) / static_cast<double>(acceleration.denominator);
        request.deceleration = static_cast<double>(deceleration.numerator) / static_cast<double>(deceleration.denominator);
        stop = args + 8;
    } else { error(id, "velocity", "invalid_arguments"); return; }
    if (std::strcmp(tokens[stop], "normal") == 0) request.stop.behavior = Core::StopBehavior::CONFIGURED_DECELERATION;
    else if (std::strcmp(tokens[stop], "fast") == 0) request.stop.behavior = Core::StopBehavior::DIRECT;
    else { error(id, "velocity", "unsupported_policy"); return; }
    std::size_t next = stop + 1;
    if (next < count && std::strcmp(tokens[next], "round") == 0) {
        ++next;
        if (next + 2 > count || !rounding(tokens[next], request.rounding) ||
            !allowance(tokens[next + 1], request.maximumQuantizationErrorRpm)) { error(id, "velocity", "invalid_arguments"); return; }
        next += 2;
        if (next < count && std::strcmp(tokens[next], "approx") == 0) {
            ++next;
            if (next >= count || request.unit.position != Core::PositionUnit::RADIANS ||
                !allowance(tokens[next++], request.maximumApproximationErrorRpm) || request.maximumApproximationErrorRpm <= 0) {
                error(id, "velocity", "invalid_arguments"); return;
            }
            request.approximate = true;
        }
    }
    if (next < count && std::strcmp(tokens[next], "ramp-round") == 0) {
        if (request.ramp != Core::VelocityRamp::ACCELERATION || next + 1 >= count ||
            !rounding(tokens[next + 1], request.rampRounding)) { error(id, "velocity", "invalid_arguments"); return; }
        next += 2;
    }
    uint32_t address = selectedAddress();
    if (count > next + 1 || (count == next + 1 && !number(tokens[next], address))) { error(id, "velocity", "invalid_arguments"); return; }
    if (address < 1 || address > 247) { error(id, "velocity", "invalid_address"); return; }
    AxisCommand query; AxisView axis;
    if (!host_.axis(host_.context, query, axis)) { error(id, "velocity", "invalid_axis_configuration"); return; }
    request.configurationGeneration = axis.configuration.generation;
    startTracked(id, "velocity", static_cast<uint8_t>(address), [&](uint32_t& operationId) {
        return host_.startVelocity(host_.context, id, static_cast<uint8_t>(address), request, operationId);
    });
    return;
}
void Console::simpleMotionRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    const Entry* entry = find(tokens[first]);
    const bool simpleSubdivision = entry->command == Command::SUBDIVISION;
    if (outputPending()) { ++inputDropped_; return; }
    if (!host_.simpleMotion) { error(id, entry->name, "unavailable"); return; }
    SimpleMotionCommand request;
    const bool move = entry->command == Command::MOVE_BY || entry->command == Command::MOVE_TO;
    const bool session = move || entry->command == Command::SETTINGS || simpleSubdivision;
    const std::size_t args = count - first - 1;
    if (simpleSubdivision) {
        uint32_t value = 0;
        if (args > 1 || (args && (!number(tokens[first+1], value) || value < 400 || value > 51200))) {
            error(id, entry->name, "subdivision_must_be_400_to_51200"); return;
        }
        request.kind = SimpleMotionCommandKind::SUBDIVISION; request.nativeValue = static_cast<uint16_t>(value);
    } else if (entry->command == Command::SETTINGS) {
        if (args) { error(id, entry->name, "invalid_arguments"); return; }
        request.kind = SimpleMotionCommandKind::SETTINGS;
    } else if (move) {
        if (args < 1 || args > 2 || !Core::parseExactNumber(tokens[first + 1], request.position.value) ||
            (args == 2 && !positionUnit(tokens[first + 2], request.position.unit))) {
            error(id, entry->name, "invalid_arguments"); return;
        }
        if (request.position.unit != Core::PositionUnit::STEPS && request.position.unit != Core::PositionUnit::DEGREES &&
            request.position.unit != Core::PositionUnit::TURNS && request.position.unit != Core::PositionUnit::MILLIMETRES) {
            error(id, entry->name, "use_steps_deg_turn_or_mm"); return;
        }
        request.kind = entry->command == Command::MOVE_BY ? SimpleMotionCommandKind::MOVE_BY : SimpleMotionCommandKind::MOVE_TO;
        request.position.relative = entry->command == Command::MOVE_BY;
        request.position.frame = request.position.unit == Core::PositionUnit::STEPS && request.position.relative ? Core::CoordinateFrame::NATIVE :
            request.position.unit == Core::PositionUnit::MILLIMETRES ? Core::CoordinateFrame::LOAD : Core::CoordinateFrame::MOTOR;
    } else if (entry->command == Command::STEPS_PER_TURN) {
        if (args != 1 || !Core::parseExactNumber(tokens[first + 1], request.position.value) ||
            request.position.value.numerator <= 0 || request.position.value.numerator > UINT32_MAX ||
            request.position.value.denominator > UINT32_MAX) {
            error(id, entry->name, "invalid_positive_scale"); return;
        }
        request.kind = SimpleMotionCommandKind::SCALE;
    } else {
        if (args > 2 || (entry->command == Command::MOTION && args > 1)) { error(id, entry->name, "invalid_arguments"); return; }
        if (args && entry->command == Command::MOTION) {
            request.kind = SimpleMotionCommandKind::SETUP;
            if (!std::strcmp(tokens[first + 1], "write")) request.setup = Core::MoveSetup::WRITE_ALL;
            else if (!std::strcmp(tokens[first + 1], "stored")) request.setup = Core::MoveSetup::USE_STORED;
            else { error(id, entry->name, "invalid_arguments"); return; }
        } else if (args) {
            Core::Rational value;
            const bool speed = entry->command == Command::SPEED;
            const char* unit = speed ? "rpm" : "ms";
            char* number = tokens[first + 1];
            const std::size_t length = std::strlen(number), unitLength = std::strlen(unit);
            const bool suffix = length > unitLength && !std::strcmp(number + length - unitLength, unit);
            if (args == 2 && (suffix || std::strcmp(tokens[first + 2], unit))) {
                error(id, entry->name, "invalid_arguments"); return;
            }
            if (suffix) number[length - unitLength] = '\0';
            if (!Core::parseExactNumber(number, value) || value.denominator != 1 ||
                value.numerator < 0 || value.numerator > (speed ? 3000 : 2000)) {
                error(id, entry->name, speed ? "speed_must_be_0_to_3000_rpm" : "ramp_must_be_0_to_2000_ms"); return;
            }
            request.kind = speed ? SimpleMotionCommandKind::SPEED : entry->command == Command::ACCEL ?
                SimpleMotionCommandKind::ACCEL : SimpleMotionCommandKind::DECEL;
            request.nativeValue = static_cast<uint16_t>(value.numerator);
        }
    }
    const bool available = availableSlot() != OUTSTANDING_SLOTS;
    SimpleMotionView view;
    if (session && available) beginWork();
    const auto result = session && !available ? Action::BUSY : host_.simpleMotion(host_.context, id, &request, view);
    if (result != Action::OK) { action(id, entry->name, result); return; }
    if (session) {
        track(id, view.operationId);
        formatSimpleMotion(id, view, true);
    } else if (entry->command == Command::STEPS_PER_TURN) {
        if (outputFormat_ == Format::HUMAN) {
            std::snprintf(output_,sizeof(output_),"Angle scale: %lld/%llu command steps per motor turn.\nThis host declaration applies after the next move's stopped-state checks; no drive setting changed.",
                static_cast<long long>(request.position.value.numerator),static_cast<unsigned long long>(request.position.value.denominator));
            emit(0,true);
        } else {
            std::snprintf(output_,sizeof(output_),"{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"stepsperturn\",\"ok\":true,\"numerator\":%lld,\"denominator\":%llu,\"device_settings_changed\":false}",
                static_cast<unsigned long>(id),static_cast<long long>(request.position.value.numerator),static_cast<unsigned long long>(request.position.value.denominator));
            emit();
        }
    } else if (outputFormat_ == Format::HUMAN) {
        char accel[24], decel[24];
        if (view.accelerationKnown) std::snprintf(accel,sizeof(accel),"%u",view.acceleration);
        else std::snprintf(accel,sizeof(accel),"use drive setting");
        if (view.decelerationKnown) std::snprintf(decel,sizeof(decel),"%u",view.deceleration);
        else std::snprintf(decel,sizeof(decel),"use drive setting");
        std::snprintf(output_,sizeof(output_),
            "Host settings: speed %u rpm; accel %s ms; decel %s ms.\nNo motor setting changed yet. Next move will %s.\nUse settings to compare with the motor's actual values.",
            view.speedRpm,accel,decel,view.setup == Core::MoveSetup::USE_STORED ? "reuse stored parameters" : "send parameters before start");
        emit(0,true);
    } else {
        std::snprintf(output_,sizeof(output_),
            "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"ok\":true,\"speed_rpm\":%u,\"acceleration\":%u,\"deceleration\":%u,\"acceleration_known\":%s,\"deceleration_known\":%s,\"ramp_units\":\"native\",\"ramp_time_unit\":\"ms\",\"setup\":\"%s\",\"device_settings_changed\":false}",
            static_cast<unsigned long>(id),entry->name,view.speedRpm,view.acceleration,view.deceleration,
            boolean(view.accelerationKnown),boolean(view.decelerationKnown),view.setup == Core::MoveSetup::USE_STORED ? "stored" : "write");
        emit();
    }
    return;
}
void Console::positionLimitsRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    // Wired bench 16 (D6): position limits [set RPM RATE RAMP case NAME | default].
    if (outputPending()) { ++inputDropped_; return; }
    if (!host_.positionLimits) { error(id, "position-limits", "unavailable"); return; }
    PositionLimitsCommand request;
    const char* verb = count > first + 2 ? tokens[first + 2] : "";
    bool valid = true;
    if (count == first + 2) request.kind = PositionLimitsCommandKind::SHOW;
    else if (!std::strcmp(verb, "default")) { request.kind = PositionLimitsCommandKind::DEFAULT; valid = count == first + 3; }
    else if (!std::strcmp(verb, "set") && count == first + 8 && !std::strcmp(tokens[first + 6], "case")) {
        request.kind = PositionLimitsCommandKind::SET;
        uint32_t rpm = 0, rate = 0, ramp = 0;
        valid = number(tokens[first + 3], rpm) && rpm <= 0xFFFF && number(tokens[first + 4], rate) &&
            number(tokens[first + 5], ramp) && ramp <= 0xFFFF && std::strlen(tokens[first + 7]) < POSITION_LIMITS_CASE_CAPACITY;
        request.limits.maximumRpm = static_cast<uint16_t>(rpm);
        request.limits.maximumCommandRate = rate;
        request.limits.minimumRampTime = static_cast<uint16_t>(ramp);
        if (valid) std::strcpy(request.caseName, tokens[first + 7]);
    } else valid = false;
    if (!valid) { error(id, "position-limits", "invalid_arguments"); return; }
    positionLimitsReply(id, request);
    return;
}
void Console::positionRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    if (outputPending()) { ++inputDropped_; return; }
    uint32_t originalId = 0;
    if (count != first + 3 || std::strcmp(tokens[first + 1], "interrupt") ||
        !number(tokens[first + 2], originalId) || !originalId) {
        error(id, "position-interrupt", "invalid_arguments"); return;
    }
    if (!host_.startPositionInterrupt || !host_.snapshot) { error(id, "position-interrupt", "unavailable"); return; }
    const uint8_t selected = selectedAddress();
    startTracked(id, "position-interrupt", selected, [&](uint32_t& operationId) {
        return host_.startPositionInterrupt(host_.context, id, originalId, operationId);
    });
    return;
}
void Console::moveRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    if (outputPending()) { ++inputDropped_; return; }
    const char* kind = count > first + 1 ? tokens[first + 1] : "";
    Core::MoveRequest move;
    if (std::strcmp(kind, "relative") == 0) move.position.relative = true;
    else if (std::strcmp(kind, "absolute") == 0) move.position.relative = false;
    else if (std::strcmp(kind, "angle") == 0) { move.position.relative = false; move.position.wrapped = true; }
    else { error(id, "move", "invalid_arguments"); return; }
    const char* command = moveCommand(move.position);
    if (!host_.startMove || !host_.snapshot || !host_.axis) { error(id, command, "unavailable"); return; }
    const std::size_t args = first + 2;
    const std::size_t required = move.position.wrapped ? 7 : 5;
    if (count < args + required) { error(id, command, "invalid_arguments"); return; }
    Core::Rational speed;
    if (!Core::parseExactNumber(tokens[args], move.position.value) ||
        !positionUnit(tokens[args + 1], move.position.unit) || !coordinateFrame(tokens[args + 2], move.position.frame)) { error(id, command, "invalid_arguments"); return; }
    std::size_t next = args + 3;
    if (move.position.wrapped) {
        if (!anglePath(tokens[next], move.position.path) || !halfTurnTie(tokens[next + 1], move.position.tie)) { error(id, command, "invalid_arguments"); return; }
        next += 2;
    }
    if (!Core::parseExactNumber(tokens[next++], speed) || speed.denominator != 1 || speed.numerator <= 0 || speed.numerator > UINT16_MAX ||
        std::strcmp(tokens[next++], "configured") != 0) { error(id, command, "invalid_arguments"); return; }
    move.speedRpm = static_cast<uint16_t>(speed.numerator); move.ramp = Core::MoveRamp::VERIFIED_CONFIGURED;
    if (next < count && std::strcmp(tokens[next], "setup") == 0) {
        if (++next >= count) { error(id, command, "invalid_arguments"); return; }
        if (std::strcmp(tokens[next], "write") == 0) move.setup = Core::MoveSetup::WRITE_ALL;
        else if (std::strcmp(tokens[next], "verify") == 0) move.setup = Core::MoveSetup::VERIFY_AND_UPDATE;
        else if (std::strcmp(tokens[next], "stored") == 0) move.setup = Core::MoveSetup::USE_STORED;
        else { error(id, command, "invalid_arguments"); return; }
        ++next;
    }
    if (next < count && std::strcmp(tokens[next], "basis") == 0) {
        if (!move.position.relative || ++next >= count || !relativeBasis(tokens[next++], move.position.basis)) { error(id, command, "invalid_arguments"); return; }
    }
    if (next < count && std::strcmp(tokens[next], "round") == 0) {
        ++next;
        if (next + 2 > count || !rounding(tokens[next], move.position.rounding) ||
            !allowance(tokens[next + 1], move.position.maximumQuantizationError)) { error(id, command, "invalid_arguments"); return; }
        next += 2;
        if (next < count && std::strcmp(tokens[next], "approx") == 0) {
            ++next;
            if (next >= count || move.position.unit != Core::PositionUnit::RADIANS ||
                !allowance(tokens[next++], move.position.maximumApproximationError) || move.position.maximumApproximationError <= 0) { error(id, command, "invalid_arguments"); return; }
            move.position.approximate = true;
        }
    }
    uint32_t address = selectedAddress();
    if (count > next + 1 || (count == next + 1 && !number(tokens[next], address))) { error(id, command, "invalid_arguments"); return; }
    if (address < 1 || address > 247) { error(id, command, "invalid_address"); return; }
    AxisCommand query; AxisView axis;
    if (!host_.axis(host_.context, query, axis)) { error(id, command, "invalid_axis_configuration"); return; }
    move.position.configurationGeneration = axis.configuration.generation;
    startTracked(id, command, static_cast<uint8_t>(address), [&](uint32_t& operationId) {
        return host_.startMove(host_.context, id, static_cast<uint8_t>(address), move, operationId);
    });
    return;
}
void Console::releaseAfterStopRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    uint32_t stopId = 0;
    if (count != first + 5 || !number(tokens[first + 2], stopId) || !stopId ||
        std::strcmp(tokens[first + 3], "mechanics-permit-release") != 0 ||
        std::strcmp(tokens[first + 4], "triggers-inhibited") != 0) {
        error(id, "motor-release", "invalid_arguments"); return;
    }
    if (outputPending()) { ++inputDropped_; return; }
    if (!host_.startReleaseAfterStop || !host_.result) { error(id, "motor-release", "unavailable"); return; }
    const bool available = availableSlot() != OUTSTANDING_SLOTS;
    uint32_t operationId = 0;
    if (available) beginWork();
    const Action result = available ? host_.startReleaseAfterStop(host_.context, id, stopId, operationId) : Action::BUSY;
    ResultView view;
    if (result == Action::OK) {
        track(id, operationId);
        host_.result(host_.context, operationId, view);
    }
    action(id, "motor-release", result, view.address, result == Action::OK ? operationId : 0);
    return;
}
void Console::actionRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    const Entry* entry = find(tokens[first]);
    Core::ActionRequest request;
    const char* actionCommand = nullptr;
    std::size_t actionArgs = first + 1;
    if (entry->command == Command::ENABLE) {
        request.kind = Core::ActionKind::ENABLE; actionCommand = "enable";
    } else if (entry->command == Command::MOTOR_RELEASE) {
        request.kind = Core::ActionKind::RELEASE; actionCommand = "motor-release";
    } else if (entry->command == Command::ALARM_CLEAR) {
        request.kind = Core::ActionKind::CLEAR_ALARM; actionCommand = "alarm-clear";
    } else if (entry->command == Command::POSITION_CLEAR) {
        request.kind = Core::ActionKind::CLEAR_POSITION; actionCommand = "position-clear";
    } else if (entry->command == Command::STOP) {
        request.kind = Core::ActionKind::STOP; actionCommand = "stop";
        if (count <= actionArgs) { error(id, "stop", "invalid_arguments"); return; }
        if (std::strcmp(tokens[actionArgs], "normal") == 0) request.stop.behavior = Core::StopBehavior::CONFIGURED_DECELERATION;
        else if (std::strcmp(tokens[actionArgs], "fast") == 0) request.stop.behavior = Core::StopBehavior::DIRECT;
        else { error(id, "stop", "unsupported_policy"); return; }
        ++actionArgs;
    }
    if (actionCommand) {
        const bool stop = request.kind == Core::ActionKind::STOP;
        if (outputPending() && !stop) { ++inputDropped_; return; }
        if (!host_.startAction || !host_.snapshot) { error(id, actionCommand, "unavailable"); return; }
        uint32_t address = selectedAddress();
        if (count > actionArgs + 1 || (count == actionArgs + 1 && !number(tokens[actionArgs], address))) {
            error(id, actionCommand, "invalid_arguments"); return;
        }
        if (address < 1 || address > 247) { error(id, actionCommand, "invalid_address"); return; }
        const bool available = availableSlot(stop) != OUTSTANDING_SLOTS;
        uint32_t operationId = 0;
        if (available) beginWork();
        const Action result = available ? host_.startAction(host_.context, id, static_cast<uint8_t>(address), request, operationId) : Action::BUSY;
        if (result == Action::OK) track(id, operationId, stop);
        ResultView stopView;
        if (stop && result == Action::OK && host_.result)
            host_.result(host_.context, operationId, stopView);
        if (stop && outputPending()) {
            retainStopReply(id, actionCommand, result, static_cast<uint8_t>(address), result == Action::OK ? operationId : 0,
                            stopView.ordinaryStop, stopView.replacedOperationId, stopView.stopEscalation);
        } else action(id, actionCommand, result, static_cast<uint8_t>(address), result == Action::OK ? operationId : 0,
                      stopView.ordinaryStop, stopView.replacedOperationId, stopView.stopEscalation);
        return;
    }
}
void Console::discoverRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    DiscoveryCommand request; bool inspect=false;
    auto& settings=request.settings;
    const auto reject = [&](const char* reason) { error(id, "discover", reason, scanProfileName(settings.profile)); };
    std::size_t at=first+1; uint16_t seen=0;
    if (count==at+1 && !std::strcmp(tokens[at],"inspect")) inspect=true;
    else if (count==at+1 && !std::strcmp(tokens[at],"cancel")) request.kind=DiscoveryCommandKind::CANCEL;
    else if (count==at+1 && !std::strcmp(tokens[at],"restore")) request.kind=DiscoveryCommandKind::RESTORE;
    else if (count==at+1 && !std::strcmp(tokens[at],"finish")) request.kind=DiscoveryCommandKind::FINISH;
    else while(at<count) {
        const char* key=tokens[at++];uint16_t flag=0;uint32_t value=0;
        if (!std::strcmp(key,"profile") || !std::strcmp(key,"manufacturer")) {
            flag=1;
            if (at >= count) { error(id,"discover","unsupported_profile","unknown"); return; }
            const char* value = tokens[at++];
            MotorControlRS::DriveProfile selected = MotorControlRS::DriveProfile::UNKNOWN;
            for (std::size_t i = 0; i < MotorControlRS::discoveryProfileCount(); ++i) {
                MotorControlRS::DiscoveryProfile candidate;
                if (!MotorControlRS::getDiscoveryProfile(i,candidate) || !scanProfile(candidate.profile)) continue;
                const char* label = !std::strcmp(key,"profile") ? candidate.profileId : candidate.manufacturerId;
                if (std::strcmp(value,label)) continue;
                if (selected != MotorControlRS::DriveProfile::UNKNOWN) { error(id,"discover","ambiguous_profile","unknown"); return; }
                selected = candidate.profile;
            }
            if (!scanProfile(selected)) { error(id,"discover","unsupported_profile","unknown"); return; }
            settings.profile = selected;
        } else if (!std::strcmp(key,"addresses")) {
            flag=2;uint32_t last=0;
            if(at+2>count || !number(tokens[at++],value) || !number(tokens[at++],last) || value<1 || last<value || last>247) {reject("invalid_addresses");return;}
            settings.first=static_cast<uint8_t>(value);settings.last=static_cast<uint8_t>(last);
        } else if (!std::strcmp(key,"tuple")) {
            HostTuple tuple;
            if(at+2>count || settings.tupleCount==DISCOVERY_MAX_TUPLES || !number(tokens[at++],tuple.baud) || !parseFormat(tokens[at++],tuple.format) || !reviewedHostTuple(tuple)) {reject("invalid_tuple");return;}
            for(uint8_t i=0;i<settings.tupleCount;++i) if(sameTuple(tuple,settings.tuples[i])) {reject("duplicate_tuple");return;}
            settings.tuples[settings.tupleCount++]=tuple;
        } else if (!std::strcmp(key,"identity")) {flag=4;settings.identity=true;}
        else if (!std::strcmp(key,"past-silent")) {flag=128;settings.pastSilent=true;}
        else {
            if (!std::strcmp(key,"query-ms")) flag=8;
            else if (!std::strcmp(key,"overall-ms")) flag=16;
            else if (!std::strcmp(key,"requests")) flag=32;
            else if (!std::strcmp(key,"results")) flag=64;
            else {reject("invalid_arguments");return;}
            const uint32_t maximum=flag==8?5000:flag==16?60000:flag==32?256:8;
            if(at>=count || !number(tokens[at++],value) || !value || value>maximum) {reject("invalid_budget");return;}
            if(flag==8) settings.queryMs=value; else if(flag==16)settings.overallMs=value;
            else if(flag==32)settings.requestLimit=static_cast<uint16_t>(value);else settings.resultLimit=static_cast<uint8_t>(value);
        }
        if(flag && (seen&flag)) {reject("duplicate_option");return;}
        seen|=flag;
    }
    if(settings.pastSilent && settings.tupleCount>1) {reject("past_silent_one_tuple");return;}
    if (!host_.discovery) { reject("unavailable"); return; }
    if(outputPending() && request.kind!=DiscoveryCommandKind::CANCEL) {++inputDropped_;return;}
    DiscoveryView view;const auto result=host_.discovery(host_.context,inspect?nullptr:&request,view);
    if(outputPending()) {++inputDropped_;return;}
    std::size_t used=0;
    const auto profile = view.scan && view.scan->operationId ? view.scan->settings.profile : settings.profile;
    if (!scanProfile(profile)) { error(id,"discover","unsupported_profile","unknown"); return; }
    if(append(output_,sizeof(output_),used,"{\"type\":\"reply\",\"profile\":\"%s\",\"id\":%lu,\"command\":\"discover\",\"ok\":%s,\"result\":\"%s\",\"action\":%d,\"scan\":",scanProfileName(profile),static_cast<unsigned long>(id),boolean(result==Action::OK),actionName(result),inspect?-1:static_cast<int>(request.kind)) &&
        discoveryScan(output_,sizeof(output_),used,view.scan) && append(output_,sizeof(output_),used,"}")) emit();
    else error(id,"discover","output_capacity",scanProfileName(profile));
    return;
}
void Console::profileListRoute(uint32_t id, char**, std::size_t first, std::size_t count) noexcept {
    if (count != first + 2) { error(id,"profile-list","invalid_arguments"); return; }
    if (outputPending()) { ++inputDropped_; return; }
    std::size_t used = 0;
    bool fits = append(output_,sizeof(output_),used,
        "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"profile-list\",\"ok\":true,\"bus_traffic\":false,\"profiles\":[",static_cast<unsigned long>(id));
    for (std::size_t i = 0; fits && i < MotorControlRS::discoveryProfileCount(); ++i) {
        MotorControlRS::DiscoveryProfile profile;
        MotorControlRS::DiscoveryCapabilities caps;
        if (!MotorControlRS::getDiscoveryProfile(i,profile).isOk() || !MotorControlRS::getDiscoveryCapabilities(profile.profile,caps).isOk()) {
            error(id,"profile-list","inventory_error"); return;
        }
        fits = (!i || append(output_,sizeof(output_),used,",")) && append(output_,sizeof(output_),used,
            "{\"manufacturer\":\"%s\",\"manufacturer_name\":\"%s\",\"profile\":\"%s\",\"name\":\"%s\",\"probe\":%s,\"identity\":%s,\"nonchanging\":%s,\"exact_model\":%s,\"firmware\":%s,\"minimum_address\":%u,\"maximum_address\":%u,\"probe_first\":%u,\"probe_count\":%u,\"identity_first\":%u,\"identity_count\":%u,\"compiled\":true,\"qualified_release_subset\":%s,\"probe_hardware_tested\":%s}",
            profile.manufacturerId,profile.manufacturerName,profile.profileId,profile.profileName,
            boolean(caps.probe),boolean(caps.identity),boolean(caps.nonChanging),boolean(caps.exactModel),boolean(caps.firmware),
            caps.minimumAddress,caps.maximumAddress,caps.probeFirst,caps.probeCount,caps.identityFirst,caps.identityCount,boolean(profile.qualifiedReleaseSubset),boolean(caps.probeHardwareTested));
    }
    if (fits && append(output_,sizeof(output_),used,"]}")) emit();
    else error(id,"profile-list","output_capacity");
    return;
}
void Console::debugRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    if (!host_.debug || !host_.snapshot) { error(id,"debug","unavailable"); return; }
    DebugMode mode=DebugMode::OFF; bool change=count==first+2;
    if (count<first+1 || count>first+2) { error(id,"debug","invalid_arguments"); return; }
    if (change) {
        if (!std::strcmp(tokens[first+1],"raw")) mode=DebugMode::RAW;
        else if (!std::strcmp(tokens[first+1],"decoded")) mode=DebugMode::DECODED;
        else if (std::strcmp(tokens[first+1],"off")) { error(id,"debug","invalid_arguments"); return; }
    }
    if (outputPending() && (!change || mode!=DebugMode::OFF)) { ++inputDropped_; return; }
    DebugSnapshot view;
    const auto result=host_.debug(host_.context,change?&mode:nullptr,view);
    if (change && result==Action::OK) trafficFormat_=outputFormat_;
    // Disabling remains possible under pressure; an existing ordinary reply
    // keeps its ownership and the diagnostic reply may be dropped.
    if (outputPending()) { ++inputDropped_; return; }
    Snapshot data;
    if (host_.snapshot) host_.snapshot(host_.context,data);
    std::size_t used=0;
    if (append(output_,sizeof(output_),used,
        "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"debug\",\"ok\":%s,\"result\":\"%s\",\"mode\":\"%s\",\"observed\":%llu,\"emitted\":%llu,\"dropped\":%llu,\"missed\":%llu,\"skipped\":%llu,\"cursor\":%llu,\"overwritten\":%lu,\"capture_dropped\":%lu,\"retained\":%u,\"capacity\":%u,\"owner\":{\"phase\":\"%s\",\"busy\":%s,\"recovery_required\":%s,\"pending\":%u,\"retained\":%u},\"capture\":{\"mode\":\"%s\",\"faults\":%lu,\"max_poll_gap_us\":%llu},\"memory\":{\"valid\":%s,\"stack_free_bytes\":%lu,\"internal_free\":%lu,\"psram_free\":%lu}}",
        static_cast<unsigned long>(id),boolean(result==Action::OK),actionName(result),
        view.mode==DebugMode::RAW?"raw":view.mode==DebugMode::DECODED?"decoded":"off",
        static_cast<unsigned long long>(view.observed),static_cast<unsigned long long>(view.emitted),
        static_cast<unsigned long long>(view.dropped),static_cast<unsigned long long>(view.missed),static_cast<unsigned long long>(view.skipped),static_cast<unsigned long long>(view.cursor),
        static_cast<unsigned long>(view.overwritten),static_cast<unsigned long>(view.captureDropped),static_cast<unsigned>(view.retained),static_cast<unsigned>(view.capacity),
        Rtu::phaseName(data.phase),boolean(data.busy),boolean(data.recoveryRequired),static_cast<unsigned>(data.pending),static_cast<unsigned>(data.retained),
        data.timerCapture?"timer":"poll",static_cast<unsigned long>(data.captureFaults),static_cast<unsigned long long>(data.maxPollGapUs),
        boolean(data.memoryValid),static_cast<unsigned long>(data.stackFreeBytes),static_cast<unsigned long>(data.internalFree),static_cast<unsigned long>(data.psramFree))) emit();
    else error(id,"debug","output_capacity");
    return;
}
void Console::positionClearFactsRoute(uint32_t id, char**, std::size_t, std::size_t) noexcept {
    if (outputPending()) { ++inputDropped_; return; }
    if (!host_.inspectPositionClearQualification) { error(id, "position-clear-qualification", "unavailable"); return; }
    PositionClearQualification p; bool valid = false;
    const bool present = host_.inspectPositionClearQualification(host_.context, p, valid);
    std::size_t used = 0;
    if (!append(output_, sizeof(output_), used,
        "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"position-clear-qualification\",\"ok\":true,\"present\":%s,\"valid\":%s,\"target\":%lu,\"address\":%u,\"generation\":%lu,\"configuration_generation\":%lu,\"semantics_qualified\":%s}",
        static_cast<unsigned long>(id), boolean(present), boolean(present && valid),
        static_cast<unsigned long>(p.target.id), p.target.address, static_cast<unsigned long>(p.target.generation),
        static_cast<unsigned long>(p.configurationGeneration), boolean(p.semanticsQualified))) {
        error(id, "position-clear-qualification", "output_full"); return;
    }
    emit(); return;
}
void Console::hostRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    if (outputPending()) { ++inputDropped_; return; }
    if (!host_.hostSerial) { error(id, "host", "unavailable"); return; }
    const std::size_t args = first + 1;
    HostSnapshot state;
    const Action queried = host_.hostSerial(host_.context, nullptr, state);
    if (queried != Action::OK) { error(id, "host", actionName(queried)); return; }
    HostRequest request; request.tuple = state.active;
    bool changing = false;
    if (count == args) {}
    else if (count == args + 1 && !std::strcmp(tokens[args], "caps")) {}
    else if (count == args + 1 && !std::strcmp(tokens[args], "restore")) { changing = request.restore = true; }
    else if (count == args + 2 && !std::strcmp(tokens[args], "baud")) {
        if (!state.activeKnown) { error(id, "host", "active_tuple_unknown"); return; }
        if (!number(tokens[args + 1], request.tuple.baud)) { error(id, "host", "invalid_tuple"); return; }
        changing = true;
    } else if (count == args + 2 && !std::strcmp(tokens[args], "fmt")) {
        if (!state.activeKnown) { error(id, "host", "active_tuple_unknown"); return; }
        if (!parseFormat(tokens[args + 1], request.tuple.format)) { error(id, "host", "invalid_tuple"); return; }
        changing = true;
    } else if (count == args + 3 && !std::strcmp(tokens[args], "set")) {
        if (!number(tokens[args + 1], request.tuple.baud) || !parseFormat(tokens[args + 2], request.tuple.format)) {
            error(id, "host", "invalid_tuple"); return;
        }
        changing = true;
    } else { error(id, "host", "invalid_arguments"); return; }
    if (changing && !supports(state, request.restore ? state.original : request.tuple)) { error(id, "host", "unsupported"); return; }
    const Action result = changing ? host_.hostSerial(host_.context, &request, state) : Action::OK;
    std::size_t used = 0;
    const bool fits = append(output_, sizeof(output_), used,
        "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"host\",\"ok\":%s,\"result\":\"%s\"",
        static_cast<unsigned long>(id), boolean(result == Action::OK), result == Action::OK ? "done" : actionName(result)) &&
        hostState(output_, sizeof(output_), used, state);
    if (!fits) { error(id, "host", "output_full"); return; }
    emit(); return;
}
namespace {
bool witnessCommand(const char* const* args, std::size_t count, PersistenceCommand& request) {
    using Kind = PersistenceCommandKind;
    if (count < 5 || !number(args[1], request.address) || !request.address || request.address > 247 ||
        !number(args[2], request.token) || !request.token ||
        !number(args[count - 1], request.bootId) || !request.bootId) return false;
    --count;
    if (count == 4 && !std::strcmp(args[0], "marker")) {
        request.kind = Kind::MARKER;
        return number(args[3], request.speed) && request.speed && request.speed <= VELOCITY_LEGACY_MAX_RPM;
    }
    if (count == 9 && !std::strcmp(args[0], "baseline") && !std::strcmp(args[3], "stored")) {
        request.kind = Kind::BASELINE;
        return number(args[4], request.sourceId) && request.sourceId && request.sourceId != request.token &&
            number(args[5], request.observedUs) &&
            request.observedUs && number(args[6], request.speed) && request.speed && request.speed <= VELOCITY_CELL_MAX_RPM &&
            number(args[7], request.acceleration) && request.acceleration <= VELOCITY_MAX_RAMP_WORD &&
            number(args[8], request.deceleration) && request.deceleration <= VELOCITY_MAX_RAMP_WORD;
    }
    if (count != 7 || !number(args[3], request.markerId) || !request.markerId ||
        !number(args[5], request.sourceId) || !request.sourceId ||
        request.sourceId == request.token || request.sourceId == request.markerId ||
        !number(args[6], request.observedUs) || !request.observedUs) return false;
    if (!std::strcmp(args[0], "restart") && !std::strcmp(args[4], "power-cycle")) request.kind = Kind::RESTART;
    else if (!std::strcmp(args[0], "restore") && !std::strcmp(args[4], "no-restart")) request.kind = Kind::RESTORE;
    else return false;
    return true;
}
} // namespace
void Console::persistenceRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    if (outputPending()) { ++inputDropped_; return; }
    if (!host_.persistence) { error(id,"persistence","unavailable"); return; }
    const std::size_t args=first+1;
    PersistenceCommand request; bool inspect=false,plan=false;
    if(count==args || (count==args+1 && !std::strcmp(tokens[args],"inspect"))) inspect=true;
    else if(count==args+1 && !std::strcmp(tokens[args],"snapshot")) request.kind=PersistenceCommandKind::SNAPSHOT;
    else if(count==args+1 && !std::strcmp(tokens[args],"verify")) request.kind=PersistenceCommandKind::VERIFY;
    else if(count==args+1 && !std::strcmp(tokens[args],"finish")) request.kind=PersistenceCommandKind::FINISH;
    else if(count==args+2 && !std::strcmp(tokens[args],"host") && !std::strcmp(tokens[args+1],"before")) request.kind=PersistenceCommandKind::SELECT_BEFORE;
    else if(count==args+2 && (!std::strcmp(tokens[args],"plan") || !std::strcmp(tokens[args],"begin"))) {
        plan=!std::strcmp(tokens[args],"plan");request.kind=plan?PersistenceCommandKind::PREVIEW:PersistenceCommandKind::BEGIN;
        if(!std::strcmp(tokens[args+1],"save")) request.request=Ess::PersistenceKind::SAVE;
        else if(!std::strcmp(tokens[args+1],"factory-restore")) request.request=Ess::PersistenceKind::FACTORY_RESTORE;
        else { error(id,"persistence","invalid_kind");return; }
    } else if (!witnessCommand(tokens + args, count - args, request)) { error(id,"persistence","invalid_arguments");return; }
    PersistenceView view;const Action result=host_.persistence(host_.context,inspect?nullptr:&request,view);
    std::size_t used=0;
    bool fits=append(output_,sizeof(output_),used,
        "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"persistence\",\"ok\":%s,\"result\":\"%s\",\"action\":%d,\"pending\":%s,\"owned\":%s,\"route_ready\":%s,\"snapshot_known\":%s,\"snapshot_failed\":%s,\"verification_attempts\":%u,\"parent_session\":%s,\"finished\":%s,\"invocations\":%u,\"invocation_limit\":2,\"restart_performed\":false,\"write_replayed\":false,\"plan\":",
        static_cast<unsigned long>(id),boolean(result==Action::OK),result==Action::OK?"done":actionName(result),inspect?-1:static_cast<int>(request.kind),
        boolean(view.pending),boolean(view.owned),boolean(view.routeReady),boolean(view.snapshotKnown),boolean(view.snapshotFailed),view.verificationAttempts,boolean(view.parentSession),boolean(view.finished),view.invocations);
    if (!inspect && (plan || request.kind==PersistenceCommandKind::BEGIN)) {
        fits=fits && append(output_,sizeof(output_),used,
            "{\"kind\":\"%s\",\"register\":45,\"value\":%u,\"writes\":1,\"scope\":\"all_parameters\",\"stopped_required\":true,\"completion\":\"unresolved\",\"durability\":\"unverified\",\"restart\":\"required_for_proof\",\"backup\":\"partial_standard_config\"}",
            persistenceKind(request.request),request.request==Ess::PersistenceKind::SAVE?66:65);
    } else fits=fits && append(output_,sizeof(output_),used,"null");
    fits=fits && append(output_,sizeof(output_),used,",\"boot_id\":%llu,\"baseline\":", static_cast<unsigned long long>(view.bootId));
    if(view.baseline) fits=fits && persistenceSnapshot(output_,sizeof(output_),used,view.baseline->beforeConfig,view.baseline->beforeIdentity,view.baseline->stationary,view.baseline->beforeSerial,view.baseline->configurationGeneration);
    else fits=fits && append(output_,sizeof(output_),used,"null");
    fits=fits && append(output_,sizeof(output_),used,",\"context\":") && persistenceContext(output_,sizeof(output_),used,view.context) &&
        append(output_,sizeof(output_),used,",\"witness\":") && persistenceWitness(output_,sizeof(output_),used,view.witness) &&
        append(output_,sizeof(output_),used,",\"host\":{\"active\":") && hostTuple(output_,sizeof(output_),used,view.host.active) &&
        append(output_,sizeof(output_),used,",\"active_known\":%s,\"blocked\":%s,\"serial_generation\":%lu,\"actual_baud\":%lu,\"failure\":\"%s\"}",
            boolean(view.host.activeKnown),boolean(view.host.blocked),static_cast<unsigned long>(view.host.generation),static_cast<unsigned long>(view.host.actualBaud),hostFailure(view.host.failure)) &&
        (!view.reason || append(output_,sizeof(output_),used,",\"reason\":\"%s\"",view.reason)) &&
        append(output_,sizeof(output_),used,"}");
    if(!fits) {error(id,"persistence","output_full");return;}
    emit();return;
}
void Console::communicationRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    if (outputPending()) { ++inputDropped_; return; }
    if (!host_.communication) { error(id,"communication","unavailable"); return; }
    const std::size_t args=first+1;
    CommunicationCommand request; bool inspect=false, plan=false;
    uint16_t reg=0,value=0;
    if (count==args || (count==args+1 && !std::strcmp(tokens[args],"inspect"))) inspect=true;
    else if (count==args+1 && !std::strcmp(tokens[args],"finish")) request.kind=CommunicationCommandKind::FINISH;
    else if (count==args+2 && (!std::strcmp(tokens[args],"host") || !std::strcmp(tokens[args],"confirm"))) {
        const bool before=!std::strcmp(tokens[args+1],"before");
        if (!before && std::strcmp(tokens[args+1],"requested")) { error(id,"communication","invalid_candidate"); return; }
        request.kind=!std::strcmp(tokens[args],"host") ? (before?CommunicationCommandKind::SELECT_BEFORE:CommunicationCommandKind::SELECT_REQUESTED) :
            (before?CommunicationCommandKind::CONFIRM_BEFORE:CommunicationCommandKind::CONFIRM_REQUESTED);
    } else if ((count==args+3 || count==args+4) && (!std::strcmp(tokens[args],"plan") || !std::strcmp(tokens[args],"begin"))) {
        plan=!std::strcmp(tokens[args],"plan"); request.kind=plan?CommunicationCommandKind::PREVIEW:CommunicationCommandKind::BEGIN;
        request.address=selectedAddress();
        uint32_t numberValue=0;
        if (!std::strcmp(tokens[args+1],"address")) {
            if (!number(tokens[args+2],numberValue) || numberValue<1 || numberValue>247) { error(id,"communication","invalid_address"); return; }
            request.request.field=Ess::CommunicationField::ADDRESS; request.request.address=static_cast<uint16_t>(numberValue); reg=0x0013; value=request.request.address;
        } else if (!std::strcmp(tokens[args+1],"baud")) {
            if (!number(tokens[args+2],numberValue) || (numberValue!=115200 && numberValue!=38400 && numberValue!=19200 && numberValue!=9600)) { error(id,"communication","invalid_baud"); return; }
            value=numberValue==115200?0:numberValue==38400?1:numberValue==19200?2:3;
            request.request.field=Ess::CommunicationField::BAUD; request.request.baud=static_cast<Ess::BaudRateCode>(value); reg=0x0014;
        } else if (!std::strcmp(tokens[args+1],"format")) {
            HostFormat format;
            if (!parseFormat(tokens[args+2],format)) { error(id,"communication","invalid_format"); return; }
            value=static_cast<uint16_t>(format); request.request.field=Ess::CommunicationField::FORMAT;
            request.request.format=static_cast<Ess::SerialFormatCode>(value); reg=0x0015;
        } else { error(id,"communication","invalid_field"); return; }
        if (count==args+4) {
            if (!number(tokens[args+3],numberValue) || numberValue<1 || numberValue>247) { error(id,"communication","invalid_address"); return; }
            request.address=static_cast<uint8_t>(numberValue);
        }
    } else { error(id,"communication","invalid_arguments"); return; }
    CommunicationView view;
    const Action result=host_.communication(host_.context,inspect?nullptr:&request,view);
    std::size_t used=0;
    bool fits=append(output_,sizeof(output_),used,
        "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"communication\",\"ok\":%s,\"result\":\"%s\",\"action\":%d,\"pending\":%s,\"owned\":%s,\"route_ready\":%s,\"save_sent\":false,\"restart_performed\":false,\"write_replayed\":false,\"plan\":",
        static_cast<unsigned long>(id),boolean(result==Action::OK),result==Action::OK?"done":actionName(result),inspect?-1:static_cast<int>(request.kind),
        boolean(view.pending),boolean(view.owned),boolean(view.routeReady));
    if (plan || request.kind==CommunicationCommandKind::BEGIN) {
        fits=fits && append(output_,sizeof(output_),used,
            "{\"field\":\"%s\",\"address\":%u,\"register\":%u,\"value\":%u,\"writes\":1,\"save\":\"%s\",\"restart\":\"%s\",\"activation\":\"unresolved\",\"prerequisites\":\"fresh_checked_config_exact_candidate_stationary_effects_route_back%s\"}",
            communicationField(request.request.field),request.address,reg,value,reg==0x0013?"required":"unresolved",reg==0x0013?"unresolved":"required",reg==0x0013?"_address_dip_off":"");
    } else fits=fits && append(output_,sizeof(output_),used,"null");
    fits=fits && append(output_,sizeof(output_),used,",\"context\":") && communicationContext(output_,sizeof(output_),used,view.context) &&
        append(output_,sizeof(output_),used,",\"host\":{\"active\":") && hostTuple(output_,sizeof(output_),used,view.host.active) &&
        append(output_,sizeof(output_),used,",\"active_known\":%s,\"blocked\":%s,\"serial_generation\":%lu,\"actual_baud\":%lu,\"failure\":\"%s\"}}",
            boolean(view.host.activeKnown),boolean(view.host.blocked),static_cast<unsigned long>(view.host.generation),static_cast<unsigned long>(view.host.actualBaud),hostFailure(view.host.failure));
    if (!fits) { error(id,"communication","output_full"); return; }
    emit(); return;
}
void Console::candidatesRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    // Wired bench 15: tuning candidates [check control|GROUP FIELD VALUE [address] | threshold VALUE | reset].
    if (outputPending()) { ++inputDropped_; return; }
    if (!host_.candidates) { error(id, "tuning-candidates", "unavailable"); return; }
    CandidatesCommand request;
    const char* verb = count > first + 2 ? tokens[first + 2] : "";
    bool valid = true;
    uint32_t value = 0;
    if (count == first + 2) request.kind = CandidatesCommandKind::SHOW;
    else if (!std::strcmp(verb, "reset")) { request.kind = CandidatesCommandKind::RESET; valid = count == first + 3; }
    else if (!std::strcmp(verb, "threshold") && count == first + 4) {
        request.kind = CandidatesCommandKind::THRESHOLD;
        valid = number(tokens[first + 3], value) && value > DEVIATION_THRESHOLD_ORDINARY_MAX && value <= 0xFFFF;
        request.value = static_cast<uint16_t>(value);
    } else if (!std::strcmp(verb, "check") && (count == first + 6 || count == first + 7)) {
        request.kind = CandidatesCommandKind::CHECK;
        const bool control = !std::strcmp(tokens[first + 3], "control");
        if (control) request.group = Ess::DriverGroup::CONTROL_SETTINGS;
        valid = control || tuningGroup(tokens[first + 3], request.group);
        const uint8_t fields = control ? 8 : Ess::tuningFieldCount(request.group);
        uint8_t slot = 0;
        while (valid && slot < fields) {
            const Probe::CandidateRow* row = candidateRow(request.group, slot);
            if (row && !std::strcmp(row->name, tokens[first + 4])) break;
            ++slot;
        }
        valid = valid && slot < fields && number(tokens[first + 5], value) && value <= 0xFFFF;
        request.slot = slot; request.value = static_cast<uint16_t>(value);
        uint32_t address = 0;
        if (valid && count == first + 7) {
            valid = number(tokens[first + 6], address) && address >= 1 && address <= 247;
            request.address = static_cast<uint8_t>(address);
        }
    } else valid = false;
    if (!valid) { error(id, "tuning-candidates", "invalid_arguments"); return; }
    candidatesReply(id, request);
    return;
}
void Console::broadcastRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    if (outputPending()) { ++inputDropped_; return; }
    // A fixed frame name selects one of five reviewed frames; never raw bytes.
    const char* kind = count == first + 3 ? tokens[first + 1] : "";
    const char* value = count == first + 3 ? tokens[first + 2] : "";
    BroadcastFrame frame;
    if (!std::strcmp(kind, "accel") && !std::strcmp(value, "300")) frame = BroadcastFrame::ACCEL_300;
    else if (!std::strcmp(kind, "accel") && !std::strcmp(value, "301")) frame = BroadcastFrame::ACCEL_301;
    else if (!std::strcmp(kind, "start") && !std::strcmp(value, "relative")) frame = BroadcastFrame::RELATIVE_START;
    else if (!std::strcmp(kind, "stop") && !std::strcmp(value, "normal")) frame = BroadcastFrame::STOP_NORMAL;
    else if (!std::strcmp(kind, "stop") && !std::strcmp(value, "fast")) frame = BroadcastFrame::STOP_FAST;
    else { error(id, "broadcast", "invalid_arguments"); return; }
    if (!host_.broadcast) { error(id, "broadcast", "unavailable"); return; }
    // Ordinary slots only: the stop reply slots stay free for unicast stops.
    if (availableSlot() == OUTSTANDING_SLOTS) { action(id, "broadcast", Action::BUSY); return; }
    uint32_t operationId = 0;
    beginWork();
    const Action result = host_.broadcast(host_.context, id, frame, 0, operationId);
    if (result == Action::OK) track(id, operationId);
    action(id, "broadcast", result, 0, result == Action::OK ? operationId : 0);
    return;
}
void Console::unconfirmedRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    if (outputPending()) { ++inputDropped_; return; }
    // Three named frames to one explicit address; never raw bytes. The writes
    // need the operator's stationary and route-back statements.
    uint32_t address = 0;
    const bool addressed = count > first + 2 && number(tokens[first + 1], address) && address >= 1 && address <= 247;
    const char* kind = addressed ? tokens[first + 2] : "";
    const auto facts = [&](std::size_t at) {
        return count == at + 2 && !std::strcmp(tokens[at], "stationary") && !std::strcmp(tokens[at + 1], "route-back");
    };
    BroadcastFrame frame;
    if (!std::strcmp(kind, "probe") && count == first + 3) frame = BroadcastFrame::UNREAD_PROBE;
    else if (!std::strcmp(kind, "baud") && count > first + 3 && !std::strcmp(tokens[first + 3], "115200") && facts(first + 4))
        frame = BroadcastFrame::UNREAD_BAUD_115200;
    else if (!std::strcmp(kind, "save") && facts(first + 3)) frame = BroadcastFrame::UNREAD_SAVE;
    else { error(id, "unconfirmed", "invalid_arguments"); return; }
    if (!host_.broadcast) { error(id, "unconfirmed", "unavailable"); return; }
    if (availableSlot() == OUTSTANDING_SLOTS) { action(id, "unconfirmed", Action::BUSY); return; }
    uint32_t operationId = 0;
    beginWork();
    const Action result = host_.broadcast(host_.context, id, frame, static_cast<uint8_t>(address), operationId);
    if (result == Action::OK) track(id, operationId);
    action(id, "unconfirmed", result, static_cast<uint8_t>(address), result == Action::OK ? operationId : 0);
}
void Console::useaddrRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    if (outputPending()) { ++inputDropped_; return; }
    uint32_t address = 0;
    if (count != first + 2 || !number(tokens[first + 1], address) || address < 1 || address > 247) {
        error(id, "useaddr", "invalid_address"); return;
    }
    if (!host_.selectTarget) { error(id, "useaddr", "unavailable"); return; }
    action(id, "useaddr", host_.selectTarget(host_.context, static_cast<uint8_t>(address)), static_cast<uint8_t>(address));
    return;
}
void Console::wiringRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    if (outputPending()) { ++inputDropped_; return; }
    if (!host_.wiring) { error(id, "wiring", "unavailable"); return; }
    const bool change = count == first + 3;
    if (count != first + 1 && !change) { error(id, "wiring", "invalid_arguments"); return; }
    WiringRequest request;
    if (change) {
        const char* terminal = tokens[first + 1];
        if (std::strlen(terminal) != 2 ||
            !((terminal[0] == 'x' && terminal[1] >= '0' && terminal[1] <= '3') ||
              (terminal[0] == 'y' && terminal[1] >= '0' && terminal[1] <= '1'))) {
            error(id, "wiring", "invalid_arguments"); return;
        }
        request.terminal = static_cast<uint8_t>(terminal[1] - '0' + (terminal[0] == 'y' ? 4 : 0));
        const char* state = tokens[first + 2];
        if (!std::strcmp(state, "connected")) request.state = Core::InputWiring::CONNECTED;
        else if (!std::strcmp(state, "unconnected")) request.state = Core::InputWiring::UNCONNECTED;
        else if (std::strcmp(state, "unknown")) { error(id, "wiring", "invalid_arguments"); return; }
    }
    WiringSnapshot view;
    const Action result = host_.wiring(host_.context, change ? &request : nullptr, view);
    std::size_t used = 0;
    // Wired bench 08: the bench output -> terminal map precedes the declarations.
    const bool mapInvalid = view.benchOutputMap == FixtureState::INVALID;
    const bool written = append(output_, sizeof(output_), used,
        "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"wiring\",\"ok\":%s,\"result\":\"%s\",\"target\":%lu,\"address\":%u,\"generation\":%lu,\"configuration_generation\":%lu,\"bench_outputs\":[%d,%d,%d,%d],\"bench_output_map\":\"%s\"%s%s%s,\"inputs\":[%u,%u,%u,%u],\"outputs\":[%u,%u]",
        static_cast<unsigned long>(id), boolean(result == Action::OK), result == Action::OK ? "done" : actionName(result),
        static_cast<unsigned long>(view.target.id), view.target.address, static_cast<unsigned long>(view.target.generation),
        static_cast<unsigned long>(view.configurationGeneration),
        view.benchOutputs[0], view.benchOutputs[1], view.benchOutputs[2], view.benchOutputs[3],
        fixtureStateName(view.benchOutputMap), mapInvalid ? ",\"bench_output_map_error\":\"" : "",
        mapInvalid ? (view.benchOutputMapError ? view.benchOutputMapError : "unknown") : "", mapInvalid ? "\"" : "",
        static_cast<unsigned>(view.inputs[0]), static_cast<unsigned>(view.inputs[1]),
        static_cast<unsigned>(view.inputs[2]), static_cast<unsigned>(view.inputs[3]), static_cast<unsigned>(view.outputs[0]), static_cast<unsigned>(view.outputs[1])) &&
        wiringSources(output_, sizeof(output_), used, "sources", view.inputSources, 4, view.outputSources, 2) &&
        boardWiring(output_, sizeof(output_), used, view.board) &&
        append(output_, sizeof(output_), used, ",\"fixture\":\"%s\"", fixtureStateName(view.fixture)) &&
        (view.fixture != FixtureState::INVALID ||
         append(output_, sizeof(output_), used, ",\"fixture_error\":\"%s\"", view.fixtureError ? view.fixtureError : "unknown")) &&
        append(output_, sizeof(output_), used, ",\"bus_traffic\":false}");
    if (!written) { error(id, "wiring", "output_full"); return; }
    emit(); return;
}
void Console::benchRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    // Local GPIO only. Like stop, it stays usable while a move or home runs.
    if (outputPending()) { ++inputDropped_; return; }
    if (!host_.benchIo) { error(id, "bench", "unavailable"); return; }
    const std::size_t args = count - first - 1;
    const char* verb = args ? tokens[first + 1] : nullptr;
    BenchIo::Request request;
    bool valid = true;
    if (!args) request.op = BenchIo::Op::SHOW;
    else if (!std::strcmp(verb, "on") && args == 3) {
        request.op = BenchIo::Op::ON;
        valid = BenchIo::outputIndex(tokens[first + 2], request.output) &&
            number(tokens[first + 3], request.holdMs) && BenchIo::validHold(request.holdMs);
    } else if (!std::strcmp(verb, "off") && args == 1) request.op = BenchIo::Op::OFF_ALL;
    else if (!std::strcmp(verb, "off") && args == 2) {
        request.op = BenchIo::Op::OFF;
        valid = BenchIo::outputIndex(tokens[first + 2], request.output);
    } else if (!std::strcmp(verb, "clear") && args == 1) request.op = BenchIo::Op::CLEAR_EDGES;
    else valid = false;
    if (!valid) { error(id, "bench", "invalid_arguments"); return; }
    BenchIo::View view;
    const Action result = host_.benchIo(host_.context, args ? &request : nullptr, view);
    std::size_t used = 0;
    const bool fits = append(output_, sizeof(output_), used,
        "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"bench\",\"ok\":%s,\"result\":\"%s\"",
        static_cast<unsigned long>(id), boolean(result == Action::OK), result == Action::OK ? "done" : actionName(result)) &&
        benchView(output_, sizeof(output_), used, view);
    if (!fits) { error(id, "bench", "output_full"); return; }
    emit(); return;
}
void Console::axisRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    const Entry* entry = find(tokens[first]);
    if (!host_.axis) { error(id, entry->name, "unavailable"); return; }
    AxisCommand request;
    auto status = axisRequest(tokens + first + 1, count - first - 1, entry->command == Command::PREPARE, request);
    AxisView view;
    if (status) status = host_.axis(host_.context, request, view);
    const int prefix = std::snprintf(output_, sizeof(output_),
        "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"ok\":%s,\"code\":\"%s\",\"detail\":%ld",
        static_cast<unsigned long>(id), entry->name, status ? "true" : "false", Core::errToString(status.code), static_cast<long>(status.detail));
    if (prefix < 0 || static_cast<std::size_t>(prefix) >= sizeof(output_)) { error(id, entry->name, "output_full"); return; }
    std::size_t used = static_cast<std::size_t>(prefix);
    if (status) {
        if (!axisView(output_, sizeof(output_), used, view, request.kind == AxisCommandKind::PREPARE)) { error(id, entry->name, "output_full"); return; }
    } else if (!append(output_, sizeof(output_), used, ",\"bus_traffic\":false,\"motion_command\":false}")) { error(id, entry->name, "output_full"); return; }
    emit(); return;
}
namespace {
// Whether the host supplies the hooks a command needs.
bool commandCallable(Command c, const Host& host) {
    switch (c) {
    case Command::MOVE_BY: case Command::MOVE_TO: case Command::SPEED: case Command::ACCEL:
    case Command::DECEL: case Command::MOTION: case Command::STEPS_PER_TURN: return host.simpleMotion != nullptr;
    case Command::AXIS: case Command::PREPARE: return host.axis != nullptr;
    case Command::MONITOR: return host.monitor != nullptr;
    case Command::LOAD: return host.load != nullptr;
    case Command::HOST: return host.hostSerial != nullptr;
    case Command::USEADDR: return host.selectTarget != nullptr;
    case Command::WIRING: return host.wiring != nullptr;
    case Command::BENCH: return host.benchIo != nullptr;
    case Command::ARM: case Command::DISARM: return host.inputStart != nullptr;
    case Command::DEBUG: return host.debug && host.snapshot;
    case Command::TARGET_PAIR: return host.targetPair != nullptr;
    case Command::MOTION_PROFILE: return host.motionProfile || host.stageProfile || (host.startDriver && host.snapshot);
    case Command::COMMUNICATION: return host.communication != nullptr;
    case Command::PERSISTENCE: return host.persistence != nullptr;
    case Command::DISCOVER: return host.discovery != nullptr;
    case Command::CAPTURE_READ: return host.startCaptureRead != nullptr;
    case Command::EXPERIMENT_READ: return host.startExperimentRead != nullptr;
    case Command::READ_EXCEPTION: return host.startExceptionRead != nullptr;
    case Command::BROADCAST: case Command::UNCONFIRMED: return host.broadcast != nullptr;
    case Command::GROUP: return host.group != nullptr;
    case Command::ENABLE: case Command::MOTOR_RELEASE: case Command::ALARM_CLEAR: case Command::STOP: case Command::POSITION_CLEAR: return host.startAction && host.snapshot;
    case Command::SETTINGS: return host.simpleMotion != nullptr;
    case Command::POSITION: return host.startPositionInterrupt && host.snapshot;
    case Command::MOVE: return host.startMove && host.snapshot && host.axis;
    case Command::VELOCITY: return host.snapshot && (host.startTypedRead || (host.startVelocity && host.axis));
    case Command::SUBDIVISION: return host.simpleMotion != nullptr;
    case Command::IO: return host.ioQualification || (host.startDriver && host.snapshot);
    case Command::TUNING: case Command::CONTROL: case Command::SEGMENT: case Command::DRIVER: return host.startDriver && host.snapshot;
    case Command::HOME: return true; // Method inventory is local; execution checks its own hooks.
    case Command::PROFILE: return true; // Local inventory does not need a transport.
    case Command::READ: return host.startTypedRead || host.startExceptionRead;
    case Command::READ_IDENTITY: case Command::READ_CONFIG: case Command::READ_STATE: return host.startTypedRead != nullptr;
    case Command::RESULT: return host.result != nullptr;
    case Command::CANCEL: return host.cancel != nullptr;
    case Command::RELEASE: return host.release != nullptr;
    case Command::TL57: return host.startTl57Probe || host.startTl57Read || host.startTl57Action || host.startTl57Move || host.startTl57Jog || host.startTl57Settings || host.startTl57Home;
    case Command::LC57: return host.startLc57Probe != nullptr;
    case Command::PROBE: return host.startProbe != nullptr;
    case Command::RECOVER: return host.recover != nullptr;
    case Command::STATS: return host.snapshot || host.resetStats;
    case Command::HEALTH: return host.snapshot != nullptr;
    case Command::CONFIG: case Command::STATUS:
    case Command::MEMORY: case Command::DRV: return host.snapshot != nullptr;
    default: return true;
    }
}
} // namespace

void Console::genericRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    const Entry* entry = find(tokens[first]);
    Ess::ExceptionRead example = Ess::ExceptionRead::EMPTY_ADDRESS;
    if (entry->command == Command::READ) {
        const std::size_t kind = first + 1;
        if (kind >= count) { error(id, "read", "invalid_arguments"); return; }
        if (std::strcmp(tokens[kind], "identity") == 0) entry = &IDENTITY_ENTRY;
        else if (std::strcmp(tokens[kind], "config") == 0) entry = &CONFIG_ENTRY;
        else if (std::strcmp(tokens[kind], "state") == 0) entry = &STATE_ENTRY;
        else if (std::strcmp(tokens[kind], "exception") == 0) {
            // The documented code names the example; the address stays optional.
            entry = &EXCEPTION_ENTRY;
            uint32_t code = 0;
            if (kind + 1 >= count || !number(tokens[kind + 1], code) || (code != 3 && code != 5 && code != 6)) {
                error(id, entry->name, "invalid_arguments"); return;
            }
            example = static_cast<Ess::ExceptionRead>(code);
            first = kind + 1;
        }
        else { error(id, "read", "invalid_arguments"); return; }
        if (entry != &EXCEPTION_ENTRY) first = kind;
    }
    const std::size_t args = count - first - 1;
    const char* arg = args ? tokens[first + 1] : nullptr;
    const bool loadCommand = entry->command == Command::LOAD;
    const bool typedCommand = entry->command == Command::READ_IDENTITY || entry->command == Command::READ_CONFIG || entry->command == Command::READ_STATE;
    const bool readCommand = entry->command == Command::PROBE || entry->command == Command::CAPTURE_READ ||
        entry->command == Command::EXPERIMENT_READ || entry->command == Command::READ_EXCEPTION || typedCommand;
    const bool optionalArg = entry->command == Command::HELP ||
        entry->command == Command::STATS || readCommand ||
        entry->command == Command::RESULT || entry->command == Command::CANCEL;
    const bool validArgs = entry->command == Command::MONITOR ? (args == 0 || args == 1 || args == 2) : loadCommand ? (args == 0 || args == 3) :
        entry->command == Command::RELEASE ? args == 1 : args <= (optionalArg ? 1U : 0U);
    if (!validArgs) {
        error(id, entry->name, "invalid_arguments"); return;
    }

    // Validate every argument before querying application state or admitting work.
    uint32_t address = 0;
    uint32_t operationId = 0;
    if ((entry->command == Command::RESULT || entry->command == Command::CANCEL || entry->command == Command::RELEASE) &&
        arg && (!number(arg, operationId) || !operationId)) {
        error(id, entry->name, "invalid_operation_id"); return;
    }
    if (readCommand && arg &&
        (!number(arg, address) || address < 1 || address > 247)) {
        error(id, entry->name, "invalid_address"); return;
    }
    if (entry->command == Command::STATS && arg && std::strcmp(arg, "reset") != 0) {
        error(id, entry->name, "invalid_arguments"); return;
    }
    LoadSettings loadSettings;
    if (loadCommand && args &&
        (!number(tokens[first + 1], loadSettings.workUs) || loadSettings.workUs > 5000 ||
         !number(tokens[first + 2], loadSettings.ownerDelayUs) || loadSettings.ownerDelayUs > 20000 ||
         !number(tokens[first + 3], loadSettings.consoleBytes) || loadSettings.consoleBytes > 256)) {
        error(id, entry->name, "invalid_arguments"); return;
    }
    MonitorSettings monitorSettings;
    if (entry->command == Command::MONITOR && args) {
        if (args == 1 && std::strcmp(arg, "off") == 0) monitorSettings.enabled = false;
        else if (args == 2 && number(arg, monitorSettings.intervalMs) &&
            monitorSettings.intervalMs >= 100 && monitorSettings.intervalMs <= 60000 &&
            number(tokens[first + 2], monitorSettings.count) && monitorSettings.count >= 1 && monitorSettings.count <= 1000)
            monitorSettings.enabled = true;
        else { error(id, "monitor", "invalid_arguments"); return; }
    }
    const Entry* described = entry->command == Command::HELP && arg ? find(arg) : nullptr;
    if (entry->command == Command::HELP && arg && !described) {
        error(id, "help", "unknown_command"); return;
    }
    if ((loadCommand || (described && described->command == Command::LOAD)) && !host_.load) {
        error(id, entry->name, "unavailable"); return;
    }
    const auto callable = [this](Command c) { return commandCallable(c, host_); };
    if (!callable(entry->command) ||
        (entry->command == Command::STATS && (arg ? !host_.resetStats : !host_.snapshot)) ||
        (described && !callable(described->command))) {
        error(id, entry->name, "unavailable"); return;
    }
    if (entry->command == Command::HELP) { helpRoute(id, tokens, first, count); return; }
    if (entry->command == Command::VERSION) {
        char wait[12] = "null";
        if (host_.enableWaitMs) std::snprintf(wait, sizeof(wait), "%lu", static_cast<unsigned long>(host_.enableWaitMs));
        std::snprintf(output_, sizeof(output_),
            "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"ok\":true,\"product\":\"MotorControl-RS\",\"protocol\":3,\"version\":\"%s\",\"outstanding_capacity\":%u,\"enable_wait_ms\":%s}",
            static_cast<unsigned long>(id), entry->name, MotorControlRS::VERSION, static_cast<unsigned>(OUTSTANDING_CAPACITY), wait);
        emit(); return;
    }
    if (entry->command == Command::CAPS) {
        Snapshot snapshot;
        if (host_.snapshot) host_.snapshot(host_.context, snapshot);
        capsRoute(id, snapshot);
        return;
    }
    if (entry->command == Command::STATS && arg) {
        host_.resetStats(host_.context); action(id, entry->name, Action::OK); return;
    }
    if (entry->command == Command::RECOVER) {
        if (availableSlot() == OUTSTANDING_SLOTS) { action(id, entry->name, Action::BUSY); return; }
        const Action result = host_.recover(host_.context, id, operationId);
        if (result == Action::OK) track(id, operationId);
        action(id, entry->name, result, 0, result == Action::OK ? operationId : 0); return;
    }
    if (entry->command == Command::CANCEL || entry->command == Command::RELEASE) {
        ResultView target;
        const bool lc = host_.result && host_.result(host_.context, operationId, target) &&
            (target.lc57Probe || target.lc57Read || target.lc57Action || target.lc57Position || target.lc57Velocity || target.lc57Settings || target.lc57Home);
        const Action result = entry->command == Command::CANCEL ?
            host_.cancel(host_.context, operationId) : host_.release(host_.context, operationId);
        action(id, entry->name, result, 0, operationId, false, 0, false,
            (target.tl57Probe || target.tl57Read || target.tl57Action || target.tl57Move || target.tl57Jog || target.tl57Settings || target.tl57Home) ? TL57_PROFILE_ID : lc ? LC57_PROFILE_ID : "ess_rs"); return;
    }
    if (entry->command == Command::RESULT) {
        ResultView view;
        if (!host_.result(host_.context, operationId, view)) { error(id, entry->name, "unavailable"); return; }
        resultRoute(id, view);
        return;
    }
    if (entry->command == Command::MONITOR) {
        MonitorSnapshot state;
        const Action result = host_.monitor(host_.context, args ? &monitorSettings : nullptr, state);
        if (result != Action::OK) { action(id, "monitor", result); return; }
        std::snprintf(output_, sizeof(output_),
            "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"monitor\",\"ok\":true,\"enabled\":%s,\"interval_ms\":%lu,\"count\":%lu,\"remaining\":%lu,\"operation_id\":%lu,\"next_due_us\":%llu,\"admitted\":%llu,\"rejected\":%llu,\"cancelled\":%llu}",
            static_cast<unsigned long>(id), boolean(state.settings.enabled), static_cast<unsigned long>(state.settings.intervalMs),
            static_cast<unsigned long>(state.settings.count), static_cast<unsigned long>(state.remaining), static_cast<unsigned long>(state.operationId),
            static_cast<unsigned long long>(state.nextDueUs), static_cast<unsigned long long>(state.admitted),
            static_cast<unsigned long long>(state.rejected), static_cast<unsigned long long>(state.cancelled));
        emit(); return;
    }
    if (loadCommand) {
        LoadSnapshot data;
        const Action result = host_.load(host_.context, args ? &loadSettings : nullptr, data);
        if (result != Action::OK) { action(id, entry->name, result); return; }
        const bool cpuValid = data.cpuValid && data.cpu0BusyPct <= 100 && data.cpu1BusyPct <= 100;
        char cpu0[5] = "null", cpu1[5] = "null";
        if (cpuValid) {
            std::snprintf(cpu0, sizeof(cpu0), "%u", static_cast<unsigned>(data.cpu0BusyPct));
            std::snprintf(cpu1, sizeof(cpu1), "%u", static_cast<unsigned>(data.cpu1BusyPct));
        }
        const int written = std::snprintf(output_, sizeof(output_),
            "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"load\",\"ok\":true,\"result\":\"done\",\"ready\":%s,\"capture_mode\":\"%s\",\"workload_us\":%lu,\"owner_delay_us\":%lu,\"console_bytes\":%lu,\"elapsed_us\":%llu,\"work_us\":%llu,\"work_iterations\":%llu,\"console_lines\":%llu,\"console_dropped\":%llu,\"capture_us\":%llu,\"capture_samples\":%llu,\"timer_callbacks\":%llu,\"sample_gap_limit_us\":%lu,\"sample_gap_exceeded\":%s,\"capture_high_water\":%lu,\"owner_gap_max_us\":%llu,\"capture_gap_max_us\":%llu,\"work_stack_free_bytes\":%lu,\"cpu_valid\":%s,\"cpu0_busy_pct\":%s,\"cpu1_busy_pct\":%s}",
            static_cast<unsigned long>(id), boolean(data.ready), data.timer ? "timer" : "poll",
            static_cast<unsigned long>(data.settings.workUs), static_cast<unsigned long>(data.settings.ownerDelayUs),
            static_cast<unsigned long>(data.settings.consoleBytes), static_cast<unsigned long long>(data.elapsedUs),
            static_cast<unsigned long long>(data.workUs), static_cast<unsigned long long>(data.workIterations),
            static_cast<unsigned long long>(data.consoleLines), static_cast<unsigned long long>(data.consoleDropped),
            static_cast<unsigned long long>(data.captureUs), static_cast<unsigned long long>(data.captureSamples),
            static_cast<unsigned long long>(data.timerCallbacks), static_cast<unsigned long>(data.sampleGapLimitUs),
            boolean(data.sampleGapExceeded), static_cast<unsigned long>(data.captureHighWater),
            static_cast<unsigned long long>(data.ownerGapMaxUs), static_cast<unsigned long long>(data.captureGapMaxUs),
            static_cast<unsigned long>(data.workStackFreeBytes), boolean(cpuValid), cpu0, cpu1);
        if (written < 0 || static_cast<std::size_t>(written) >= sizeof(output_)) {
            error(id, entry->name, "output_full"); return;
        }
        emit(); return;
    }

    Snapshot data;
    if (host_.snapshot) host_.snapshot(host_.context, data);
    if (readCommand) {
        if (!arg) address = data.address;
        if (address < 1 || address > 247) { error(id, entry->name, "invalid_address"); return; }
        if (availableSlot() == OUTSTANDING_SLOTS) { action(id, entry->name, Action::BUSY); return; }
        const auto start = entry->command == Command::CAPTURE_READ ? host_.startCaptureRead :
            entry->command == Command::EXPERIMENT_READ ? host_.startExperimentRead : host_.startProbe;
        beginWork();
        const Action result = typedCommand ? host_.startTypedRead(host_.context, id, static_cast<uint8_t>(address),
            entry->command == Command::READ_IDENTITY ? Ess::ReadKind::IDENTITY : entry->command == Command::READ_CONFIG ? Ess::ReadKind::CONFIG : Ess::ReadKind::STATE, operationId) :
            entry->command == Command::READ_EXCEPTION ?
            host_.startExceptionRead(host_.context, id, static_cast<uint8_t>(address), example, operationId) :
            start(host_.context, id, static_cast<uint8_t>(address), operationId);
        if (result == Action::OK) track(id, operationId);
        action(id, entry->name, result, static_cast<uint8_t>(address), result == Action::OK ? operationId : 0);
        return;
    }
    snapshotRoute(id, tokens, first, data);
}
// Prints all callable commands or one command's syntax; genericRoute checked the arguments.
void Console::helpRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept {
    const Entry* described = count - first > 1 ? find(tokens[first + 1]) : nullptr;
    const auto callable = [this](Command c) { return commandCallable(c, host_); };
    const HelpText details = described ? helpText(*described, host_) : HelpText{nullptr, nullptr, nullptr, false};
    if (outputFormat_ == Format::HUMAN) {
        std::size_t used=0; bool fits=true;
        if (described) {
            fits=append(output_,sizeof(output_),used,"%s\nUsage: %s\n",described->name,details.syntax) &&
                append(output_,sizeof(output_),used,"%s",details.description);
            if (described->command == Command::STOP)
                fits=fits && append(output_,sizeof(output_),used,
                    "\nFast stop uses reserved priority after the current bus transaction settles.\nIt requires working RS485 communication; it is not a hardwired emergency-stop circuit.");
            if (const char* example=helpExample(described->command, host_))
                fits=fits && append(output_,sizeof(output_),used,"\nExamples:\n  %s",example);
            fits=fits && append(output_,sizeof(output_),used,"\nArguments in [brackets] are optional. Use @ID before the command for full JSON evidence.");
        } else {
            fits=append(output_,sizeof(output_),used,"MotorControl-RS: all commands\nOne menu for everyday control and diagnostics; no separate advanced list.\nUse help COMMAND for syntax and examples. Prefix @ID for JSON evidence.\n");
            const char* groups[]={"Motor operations","Read and observe","Drive settings","Host and setup","Operation results","Diagnostics","Getting started"};
            for (const char* group:groups) {
                bool heading=false;
                for (const Entry& item:COMMANDS) {
                    if (!callable(item.command) || std::strcmp(helpGroup(item.command),group)) continue;
                    if (!heading) { fits=fits && append(output_,sizeof(output_),used,"\n[%s]\n",group); heading=true; }
                    fits=fits && append(output_,sizeof(output_),used,"  %-16s ",item.name) &&
                        append(output_,sizeof(output_),used,"%s",helpText(item, host_).description) && append(output_,sizeof(output_),used,"\n");
                }
            }
            if (host_.simpleMotion)
                fits=fits && append(output_,sizeof(output_),used,
                    "\nExample defaults: 60 rpm, 100 ms ramps, assumed 1000 command steps/turn. No automatic motion.\n");
            fits=fits && append(output_,sizeof(output_),used,"\nAccepted operations finish asynchronously. Cancel is local; it does not stop the motor.");
        }
        if (!fits) { error(id,"help","output_full"); return; }
        emit(0,true); return;
    }
    if (described) {
        std::snprintf(output_, sizeof(output_),
            "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"help\",\"ok\":true,\"syntax\":\"%s\",\"effect\":\"%s\",\"bus_traffic\":%s}",
            static_cast<unsigned long>(id), details.syntax, details.effect, boolean(details.bus));
    } else {
        const int prefix = std::snprintf(output_, sizeof(output_),
            "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"help\",\"ok\":true,\"commands\":[", static_cast<unsigned long>(id));
        if (prefix < 0 || static_cast<std::size_t>(prefix) >= sizeof(output_)) { error(id, "help", "output_full"); return; }
        std::size_t used = static_cast<std::size_t>(prefix);
        bool firstName = true;
        for (const Entry& item : COMMANDS) {
            if (!callable(item.command)) continue;
            const int written = std::snprintf(output_ + used, sizeof(output_) - used,
                "%s\"%s\"", firstName ? "" : ",", item.name);
            if (written < 0 || static_cast<std::size_t>(written) >= sizeof(output_) - used) { error(id, "help", "output_full"); return; }
            used += static_cast<std::size_t>(written);
            firstName = false;
        }
        if (sizeof(output_) - used < 3) { error(id, "help", "output_full"); return; }
        std::snprintf(output_ + used, sizeof(output_) - used, "]}");
    }
    emit(); return;
}
// Reports the implemented routes and explicit capability gaps from the
// snapshot genericRoute read. The caller owns it to keep one Snapshot frame.
void Console::capsRoute(uint32_t id, const Snapshot& snapshot) noexcept {
    const auto callable = [this](Command c) { return commandCallable(c, host_); };
    const auto caps = Ess::readCapabilities();
    std::snprintf(output_, sizeof(output_),
        "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"caps\",\"ok\":true,\"probe\":%s,\"identity\":%s,\"config\":%s,\"state\":%s,\"velocity_parameters\":%s,\"homing_parameters\":%s,\"max_steps\":%u,\"max_reply_bytes\":%u,\"writes\":%s,\"motion\":%s,\"write_response_confirmed\":%s,\"axis_reserved\":%s,\"actions\":%s,\"device_queue_guarantee\":false,\"velocity\":%s,\"configured_ramp_policy\":true,\"acceleration_mapping\":\"velocity\",\"velocity_unsupported\":[\"jerk\",\"blending\",\"live_updates\",\"torque\",\"current\"],\"driver_settings\":%s,\"limit_pair_writes\":true,\"limit_pair_word_order\":0,\"soft_limit_enable\":\"home_35_or_switch_auxiliary_7_soft_limits_fact\",\"limit_input_starts\":\"refused\",\"home_offset\":\"order_0_method_35_auxiliary_6_moving_any_auxiliary\",\"home\":%s,\"home_methods\":[1,2,3,4,5,6,7,8,9,10,11,12,13,14,17,18,19,20,21,22,23,24,25,26,27,28,29,30,33,34,35],\"home_physical_qualified\":false,\"io_settings\":%s,\"input_terminals\":4,\"output_terminals\":2,\"no_function\":0,\"input_function_codes\":[0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17],\"output_function_codes\":[0,1,2,3,4,5,9,10],\"output_function_11\":\"not_admitted\",\"cross_mapped_custom\":\"not_admitted\",\"output_status_mapping\":\"recorded_y0\",\"input_mask\":15,\"output_mask\":3,\"external_enable_precedence\":\"release_input\",\"electrical_output_state_known\":false,\"segment_storage\":16,\"maximum_input_selections\":8,\"segment_execution\":\"external_input\",\"segment_pulse_writes\":true,\"segment_pulse_claim\":\"order_0_signed\",\"segment_arm\":\"pt_records_1_8_three_selectors\",\"negative_segment_speed_encoding\":\"start_speed_unresolved\",\"control_settings\":%s,\"control_algorithm_codes\":[1,2],\"configured_encoder_is_identification\":false,\"current_percent_base\":\"unresolved\",\"effective_current_limit_from_peak\":false,\"tuning\":%s,\"tuning_groups\":[\"filters\",\"current-loop\",\"la\",\"collision\"],\"tuning_physical_scaling_known\":false,\"collision_003b_003c_access\":\"unresolved\",\"persistence\":%s,\"persistence_operations\":[\"save\"],\"persistence_refused_operations\":{\"factory_restore\":\"recommissioning_unavailable\"},\"persistence_verified_all\":false,\"persistence_invocation_limit\":2}",
        static_cast<unsigned long>(id), boolean(caps.probe && callable(Command::PROBE)), boolean(caps.identity && callable(Command::READ_IDENTITY)), boolean(caps.config && callable(Command::READ_CONFIG)), boolean(caps.state && callable(Command::READ_STATE)), boolean(caps.velocityParameters && host_.startTypedRead && host_.snapshot), boolean(caps.homingParameters && host_.startTypedRead && host_.snapshot), caps.maxSteps, caps.maxReplyBytes,
        boolean(callable(Command::ENABLE) || callable(Command::MOVE) || (host_.startVelocity && host_.snapshot && host_.axis) || callable(Command::DRIVER) || (host_.startHome && host_.snapshot && host_.axis) || callable(Command::COMMUNICATION) || callable(Command::PERSISTENCE) || callable(Command::MOTION_PROFILE) || callable(Command::TARGET_PAIR)),
        boolean(host_.startMove && host_.snapshot && host_.axis), boolean(snapshot.writeResponseConfirmed), boolean(snapshot.axisReserved), callable(Command::ENABLE) ? "[\"enable\",\"release\",\"clear_alarm\",\"clear_position\",\"stop_normal\",\"stop_fast\"]" : "[]", boolean(host_.startVelocity && host_.snapshot && host_.axis), boolean(host_.startDriver && host_.snapshot), boolean(host_.startHome && host_.snapshot && host_.axis), boolean(host_.startDriver && host_.snapshot), boolean(host_.startDriver && host_.snapshot), boolean(host_.startDriver && host_.snapshot), boolean(host_.persistence != nullptr));
    std::size_t used=std::strlen(output_);if(used) --used;
    if(!append(output_,sizeof(output_),used,",\"discovery\":%s,\"discovery_profiles\":%u,\"lc57_probe\":%s,\"tl57_probe\":%s,\"tl57_read\":%s,\"tl57_action\":%s,\"tl57_move\":%s,\"tl57_jog\":%s,\"tl57_path\":%s,\"tl57_home\":%s,\"tl57_limits\":%s,\"tl57_io\":%s,\"tl57_direction\":%s,\"tl57_serial\":%s,\"tl57_persistence\":%s,\"tl57_factory_restore\":\"unsupported\",\"scan_profiles\":%s,\"discovery_nonchanging\":true,\"discovery_max_tuples\":%u,\"discovery_max_results\":%u,\"discovery_model_mapping\":\"unresolved\",\"discovery_manufacturer_confirmation\":false,\"capability_scope\":\"implemented_application_routes\",\"unsupported\":[\"torque_motion\",\"current_motion\",\"serial_segment_start\"],\"unresolved\":[\"collision_homing\",\"nonzero_home_offset\",\"paired_native_settings\"],\"position_start_speed_write\":%s,\"homing_auxiliary_write\":%s,\"unimplemented\":[],\"coverage_inventory\":\"docs/reference/ess_rs_operations.json\"}",
        boolean(host_.discovery!=nullptr),static_cast<unsigned>(MotorControlRS::discoveryProfileCount()),boolean(host_.startLc57Probe != nullptr),boolean(host_.startTl57Probe != nullptr),boolean(host_.startTl57Read != nullptr),boolean(host_.startTl57Action != nullptr),boolean(host_.startTl57Move != nullptr),boolean(host_.startTl57Jog != nullptr),boolean(host_.startTl57Settings != nullptr),boolean(host_.startTl57Home != nullptr),boolean(host_.startTl57Settings != nullptr),boolean(host_.startTl57Settings != nullptr),boolean(host_.startTl57Settings != nullptr),boolean(host_.startTl57Settings && host_.tl57SerialTransition),boolean(host_.startTl57Settings != nullptr),host_.discovery ? "[\"ess_rs\",\"lichuan_lc57bk_rs485\",\"lichuan_tl57_rs485\"]" : "[]",DISCOVERY_MAX_TUPLES,DISCOVERY_MAX_RESULTS,
        boolean(host_.startDriver && host_.snapshot), boolean(host_.startDriver && host_.snapshot))) {
        error(id,"caps","output_capacity");return;
    }
    used=std::strlen(output_); if(used) --used;
    const bool routes = host_.qualification != nullptr;
    if(!append(output_,sizeof(output_),used,",\"position_interrupt_stored\":%s,\"position_interrupt_completion\":\"not_observed\",\"position_interrupt_new_target\":false,\"qualification_routes\":{\"home\":%s,\"velocity\":%s,\"position_clear\":%s,\"start_speed_relation\":%s,\"io\":%s}}",
        boolean(callable(Command::POSITION)), boolean(routes), boolean(routes), boolean(routes), boolean(routes), boolean(host_.ioQualification != nullptr))) { error(id,"caps","output_capacity"); return; }
    used=std::strlen(output_); if(used) --used;
    if(!append(output_,sizeof(output_),used,",\"input_start\":%s,\"input_start_kinds\":[\"position\",\"segment\",\"velocity\",\"pv\"],\"input_start_functions\":[7,8,9,10,12,13],\"input_start_refused_kinds\":{\"home\":\"staging_not_delivered\"},\"pv_layouts\":[\"pin3\",\"pv2-deadman\",\"pv-pt-mix\"],\"pt_layouts\":[\"pin3\",\"pt2-deadman\"],\"negative_pv_speed\":\"twos_complement\",\"input_start_modes\":[\"relative\",\"absolute\",\"absolute-by\"],\"input_start_trigger_outputs\":[\"mosfet1\",\"mosfet2\"],\"input_start_width_ms\":[%lu,%lu],\"input_start_poll_ms\":[%lu,%lu],\"input_start_window_ms\":[%lu,%lu],\"input_start_post_release_ms\":%lu,\"input_start_post_release_samples\":%u,\"input_start_max_read_age_ms\":%lu,\"input_start_members\":%u,\"input_start_retrigger\":false}",
        boolean(host_.inputStart != nullptr), static_cast<unsigned long>(INPUT_START_MIN_WIDTH_MS), static_cast<unsigned long>(INPUT_START_MAX_WIDTH_MS),
        static_cast<unsigned long>(INPUT_START_MIN_POLL_MS), static_cast<unsigned long>(INPUT_START_MAX_POLL_MS),
        static_cast<unsigned long>(INPUT_START_MIN_WINDOW_MS), static_cast<unsigned long>(INPUT_START_MAX_WINDOW_MS),
        static_cast<unsigned long>(Ess::INPUT_START_POST_RELEASE_US / 1000), static_cast<unsigned>(Ess::INPUT_START_POST_RELEASE_SAMPLES),
        static_cast<unsigned long>(INPUT_START_MAX_READ_AGE_MS), static_cast<unsigned>(INPUT_START_MEMBERS))) { error(id,"caps","output_capacity"); return; }
    // Stage 09: the three documented FC03 exception examples (function manual p11).
    used=std::strlen(output_); if(used) --used;
    if(!append(output_,sizeof(output_),used,",\"exception_read\":%s,\"exception_read_codes\":[3,5,6]}",
        boolean(callable(Command::READ_EXCEPTION)))) { error(id,"caps","output_capacity"); return; }
    // Wired bench 14: the active velocity limits of the selected axis (local, no traffic).
    VelocityLimitsView limits;
    if (host_.velocityLimits) host_.velocityLimits(host_.context, nullptr, limits);
    used=std::strlen(output_); if(used) --used;
    if(!append(output_,sizeof(output_),used,",\"velocity_limits\":{\"route\":%s,\"source\":\"%s\",\"max_rpm\":%u,\"max_duration_ms\":%lu,\"subdivision\":%u,\"max_rate\":%lu,\"legacy_max_rpm\":%u,\"legacy_max_duration_ms\":%lu,\"cell_max_duration_ms\":%lu,\"cell_armed\":%s,\"raised\":%s,\"promoted_count\":%u},\"jog_setter\":%s}",
        boolean(host_.velocityLimits != nullptr), velocityLimitsSourceName(limits.source), limits.maximumRpm,
        static_cast<unsigned long>(limits.maximumDurationMs), limits.subdivision, static_cast<unsigned long>(limits.maximumRate),
        VELOCITY_LEGACY_MAX_RPM, static_cast<unsigned long>(VELOCITY_LEGACY_MAX_DURATION_MS),
        static_cast<unsigned long>(VELOCITY_MAX_DURATION_MS), boolean(limits.cellArmed), boolean(limits.raised), limits.promotedCount,
        boolean(host_.parameterWrite != nullptr))) { error(id,"caps","output_capacity"); return; }
    emit(); return;
}
// Formats one retained result that genericRoute looked up without consuming it.
void Console::resultRoute(uint32_t id, const ResultView& view) noexcept {
    if (view.simpleMotion) { formatSimpleMotion(id, *view.simpleMotion, true); return; }
    setReportSerial(&view.serialTuple, view.serialGeneration);
    if (view.tl57Jog) {
        if (!formatTl57Jog(id, view.commandId, view.address, view.operationId, *view.tl57Jog, true, view.pending))
            error(id, "result", "output_full", TL57_PROFILE_ID);
        return;
    }
    if (view.tl57Move) {
        if (!formatTl57Move(id, view.commandId, view.address, view.operationId, *view.tl57Move, true, view.pending))
            error(id, "result", "output_full", TL57_PROFILE_ID);
        return;
    }
    if (view.tl57Settings) {
        if (!formatTl57Settings(id, view.commandId, view.address, view.operationId, *view.tl57Settings, true, view.pending))
            error(id, "result", "output_full", TL57_PROFILE_ID);
        return;
    }
    if (view.tl57Home) {
        if (!formatTl57Home(id, view.commandId, view.address, view.operationId, *view.tl57Home, true, view.pending))
            error(id, "result", "output_full", TL57_PROFILE_ID);
        return;
    }
    if (view.tl57Action) {
        if (!formatTl57Action(id, view.commandId, view.address, view.operationId, *view.tl57Action, true, view.pending))
            error(id, "result", "output_full", TL57_PROFILE_ID);
        return;
    }
    if (view.tl57Read) {
        if (!formatTl57Read(id, view.commandId, view.address, view.operationId, *view.tl57Read, true, view.pending))
            error(id, "result", "output_full", TL57_PROFILE_ID);
        return;
    }
    if (view.tl57Probe) {
        if (!formatTl57Probe(id, view.commandId, view.address, view.operationId, *view.tl57Probe, true, view.pending))
            error(id, "result", "output_full", TL57_PROFILE_ID);
        return;
    }
    if (view.lc57Probe) {
        if (!formatLc57Probe(id, view.commandId, view.address, view.operationId, *view.lc57Probe, true, view.pending))
            error(id, "result", "output_full", LC57_PROFILE_ID);
        return;
    }
    if (view.lc57Read) {
        if (!formatLc57Read(id, view.commandId, view.address, view.operationId, *view.lc57Read, true, view.pending))
            error(id, "result", "output_full", LC57_PROFILE_ID);
        return;
    }
    if (view.lc57Action) {
        if (!formatLc57Action(id, view.commandId, view.address, view.operationId, *view.lc57Action, true, view.pending))
            error(id, "result", "output_full", LC57_PROFILE_ID);
        return;
    }
    if (view.lc57Position) {
        if (!formatLc57Position(id, view.commandId, view.address, view.operationId, *view.lc57Position, true, view.pending))
            error(id, "result", "output_full", LC57_PROFILE_ID);
        return;
    }
    if (view.lc57Home) {
        if (!formatLc57Home(id, view.commandId, view.address, view.operationId, *view.lc57Home, true, view.pending))
            error(id, "result", "format_overflow", LC57_PROFILE_ID);
        return;
    }
    if (view.lc57Settings) {
        if (!formatLc57Settings(id, view.commandId, view.address, view.operationId, *view.lc57Settings, true, view.pending))
            error(id, "result", "format_overflow", LC57_PROFILE_ID);
        return;
    }
    if (view.lc57Velocity) {
        if (!formatLc57Velocity(id, view.commandId, view.address, view.operationId, *view.lc57Velocity, true, view.pending))
            error(id, "result", "output_full", LC57_PROFILE_ID);
        return;
    }
    if (view.targetPair) {
        if (!formatTargetPair(id, view.commandId, *view.targetPair, true)) error(id, "result", "output_full");
        return;
    }
    if (view.profileStage) {
        if (!formatProfileStage(id, view.commandId, *view.profileStage, true)) error(id, "result", "output_full");
        return;
    }
    if (view.group) {
        if (!view.pending) { if (!formatGroup(id, view.commandId, view.operationId, *view.group, true)) error(id, "result", "output_full"); return; }
        std::size_t used = 0;
        if (!append(output_, sizeof(output_), used,
            "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"result\",\"command_id\":%lu,\"operation_id\":%lu,\"ok\":true,\"result\":\"pending\",\"recovery\":false,\"group_kind\":\"%s\"}",
            static_cast<unsigned long>(id), static_cast<unsigned long>(view.commandId), static_cast<unsigned long>(view.operationId),
            groupKindName(view.group->kind)) || !appendReportSerial(used)) { error(id, "result", "output_full"); return; }
        emit(); return;
    }
    if (view.pending) {
        std::snprintf(output_, sizeof(output_),
            "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"result\",\"command_id\":%lu,\"operation_id\":%lu,\"ok\":true,\"result\":\"pending\",\"recovery\":%s,\"capture_read\":%s,\"read_kind\":%s,\"action_kind\":%s,\"stop_policy\":%s,\"move_kind\":%s,\"velocity\":%s,\"driver\":%s,\"home\":%s}",
            static_cast<unsigned long>(id), static_cast<unsigned long>(view.commandId),
            static_cast<unsigned long>(view.operationId), boolean(view.recovery), boolean(view.captureRead),
            !view.typedRead ? "null" : view.typedRead->kind == Ess::ReadKind::IDENTITY ? "\"identity\"" : view.typedRead->kind == Ess::ReadKind::CONFIG ? "\"config\"" : view.typedRead->kind == Ess::ReadKind::VELOCITY_PARAMETERS ? "\"velocity_parameters\"" : view.typedRead->kind == Ess::ReadKind::HOMING_PARAMETERS ? "\"homing_parameters\"" : "\"state\"",
            !view.actionContext ? "null" : view.actionContext->request.kind == Core::ActionKind::ENABLE ? "\"enable\"" : view.actionContext->request.kind == Core::ActionKind::RELEASE ? "\"release\"" : view.actionContext->request.kind == Core::ActionKind::CLEAR_ALARM ? "\"clear_alarm\"" : view.actionContext->request.kind == Core::ActionKind::CLEAR_POSITION ? "\"clear_position\"" : "\"stop\"",
            view.actionContext ? stopPolicy(view.actionContext->request) : "null", view.moveContext ? (view.moveContext->request.position.wrapped ? "\"angle\"" : view.moveContext->request.position.relative ? "\"relative\"" : "\"absolute\"") : "null", boolean(view.velocityContext != nullptr), boolean(view.driverContext != nullptr), boolean(view.homeContext != nullptr));
        std::size_t used = std::strlen(output_);
        if (view.experimentRead) {
            --used;
            if (!append(output_, sizeof(output_), used, ",\"experiment_read\":true}")) { error(id, "result", "output_full"); return; }
        }
        if (view.exceptionRead) {
            --used;
            if (!append(output_, sizeof(output_), used, ",\"exception_read\":true,\"request\":\"%s\"}",
                exceptionRequestName(view.exceptionRead))) { error(id, "result", "output_full"); return; }
        }
        if (view.ordinaryStop) {
            --used;
            if (!append(output_, sizeof(output_), used, ",\"replaced_operation_id\":%lu,\"stop_escalation\":%s}",
                static_cast<unsigned long>(view.replacedOperationId), boolean(view.stopEscalation))) {
                error(id, "result", "output_full"); return;
            }
        }
        if (view.moveContext) {
            --used;
            if (!append(output_, sizeof(output_), used, ",\"position_interrupt\":%s",
                boolean(view.moveContext->interruption == Ess::PositionInterruption::INTERRUPT_CURRENT)) ||
                (view.moveRelation.originalOperationId && !moveRelation(output_, sizeof(output_), used, view.moveRelation)) ||
                !append(output_, sizeof(output_), used, "}")) { error(id, "result", "output_full"); return; }
        }
        --used;
        if (!stopRecoveryEvidence(output_, sizeof(output_), used, &view) ||
            !append(output_, sizeof(output_), used, "}") ||
            !appendReportSerial(used)) { error(id, "result", "output_full"); return; }
        emit();
    } else if (view.homeContext) formatHome(id, view.commandId, view.operationId, *view.homeContext, true, view.interruptedByStop);
    else if (view.driverContext) formatDriver(id, view.commandId, view.operationId, *view.driverContext, true);
    else if (view.velocityContext) formatVelocity(id, view.commandId, view.operationId, *view.velocityContext, true, view.interruptedByStop, &view);
    else if (view.moveContext) formatMove(id, view.commandId, view.operationId, *view.moveContext, true, view.interruptedByStop, view.moveRelation);
    else if (view.actionContext) formatAction(id, view.commandId, view.operationId, *view.actionContext, true, view.interruptedByStop, &view);
    else if (view.typedRead) formatRead(id, view.commandId, view.operationId, *view.typedRead, true);
    else if (view.recovery) formatRecovery(id, view.commandId, view.operationId, view.recoveryResult, true);
    else formatProbe(id, view.commandId, view.address, view.operationId, view.probe, true);
    return;
}
// Formats the drv, config, status, health, stats and memory replies from the
// snapshot genericRoute read.
void Console::snapshotRoute(uint32_t id, char** tokens, std::size_t first, const Snapshot& data) noexcept {
    const Entry* entry = find(tokens[first]);
    char rawModel[8] = "null", age[24] = "null", probeAddress[5] = "null", modelAddress[5] = "null";
    if (data.modelKnown && data.observedEarliestUs)
        std::snprintf(age, sizeof(age), "%llu", static_cast<unsigned long long>(data.ageMs));
    if (data.probeKnown) std::snprintf(probeAddress, sizeof(probeAddress), "%u", data.probeAddress);
    if (data.modelKnown) {
        std::snprintf(rawModel, sizeof(rawModel), "%u", data.rawModel);
        std::snprintf(modelAddress, sizeof(modelAddress), "%u", data.modelAddress);
    }
    switch (entry->command) {
    case Command::DRV: {
        const int written = std::snprintf(output_, sizeof(output_),
            "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"drv\",\"ok\":true,\"phase\":\"%s\",\"busy\":%s,\"transmit_enabled\":%s,\"recovery_required\":%s,\"pending\":%u,\"retained\":%u,\"reserved\":%u,\"pending_capacity\":%u,\"result_capacity\":%u,\"outstanding_capacity\":%u,\"operation_id\":%lu,\"output_queued\":%u,\"output_blocked\":%llu,\"output_short_writes\":%llu,\"input_bytes\":%llu,\"input_lines\":%llu,\"input_dropped\":%llu,\"stop_evidence_overwritten\":%llu,\"automatic_recovery_operation_id\":%lu,\"recovery_guard_until_us\":%llu,\"request_deadline_us\":%llu,\"capture_mode\":\"%s\",\"read_budget\":%lu,\"model_address\":%s,\"model_operation_id\":%lu,\"observed_earliest_us\":%llu,\"observed_latest_us\":%llu,\"delivered_us\":%llu,\"previous_runtime\":{\"valid\":%s,\"stage\":%lu,\"uptime_ms\":%lu,\"loops\":%lu,\"input_lines\":%lu,\"output_queued\":%lu,\"output_blocked\":%lu},\"owner_watchdog\":{\"subscribed\":%s,\"error\":%ld,\"timeout_ms\":%lu,\"last_feed_us\":%llu,\"completed_loops\":%llu},\"reset_reason\":%lu}",
            static_cast<unsigned long>(id), Rtu::phaseName(data.phase), boolean(data.busy),
            boolean(data.transmitEnabled), boolean(data.recoveryRequired),
            static_cast<unsigned>(data.pending), static_cast<unsigned>(data.retained), static_cast<unsigned>(data.reserved),
            static_cast<unsigned>(data.pendingCapacity), static_cast<unsigned>(data.resultCapacity),
            static_cast<unsigned>(data.outstandingCapacity), static_cast<unsigned long>(data.operationId),
            static_cast<unsigned>(data.outputQueued), static_cast<unsigned long long>(data.outputBlocked),
            static_cast<unsigned long long>(data.outputShortWrites), static_cast<unsigned long long>(data.inputBytes),
            static_cast<unsigned long long>(data.inputLines), static_cast<unsigned long long>(data.inputDropped),
            static_cast<unsigned long long>(data.stopEvidenceOverwritten), static_cast<unsigned long>(data.automaticRecoveryOperationId),
            static_cast<unsigned long long>(data.recoveryGuardUntilUs),
            static_cast<unsigned long long>(data.deadlineUs), data.timerCapture ? "timer" : "poll",
            static_cast<unsigned long>(data.readBudget), modelAddress, static_cast<unsigned long>(data.modelOperationId),
            static_cast<unsigned long long>(data.observedEarliestUs), static_cast<unsigned long long>(data.observedLatestUs),
            static_cast<unsigned long long>(data.deliveredUs), boolean(data.previousRuntimeValid),
            static_cast<unsigned long>(data.previousRuntimeStage), static_cast<unsigned long>(data.previousRuntimeUptimeMs),
            static_cast<unsigned long>(data.previousRuntimeLoops), static_cast<unsigned long>(data.previousRuntimeInputLines),
            static_cast<unsigned long>(data.previousRuntimeOutputQueued), static_cast<unsigned long>(data.previousRuntimeOutputBlocked),
            boolean(data.ownerWatchdog), static_cast<long>(data.ownerWatchdogError), static_cast<unsigned long>(data.ownerWatchdogTimeoutMs),
            static_cast<unsigned long long>(data.ownerWatchdogFeedUs), static_cast<unsigned long long>(data.ownerCompletedLoops),
            static_cast<unsigned long>(data.resetReason));
        if (written < 0 || static_cast<std::size_t>(written) >= sizeof(output_)) { error(id, entry->name, "output_full"); return; }
        std::size_t used = static_cast<std::size_t>(written) - 1;
        if (!ConsoleReport::append(output_, sizeof(output_), used,
                ",\"usb_stall\":{\"count\":%lu,\"nudges\":%lu,\"longest_us\":%llu,\"active\":%s,\"int_raw\":%lu,\"int_ena\":%lu,\"in_fifo\":%lu,\"endpoint\":%lu,\"connected\":%s}}",
                static_cast<unsigned long>(data.usbStallCount), static_cast<unsigned long>(data.usbStallNudges),
                static_cast<unsigned long long>(data.usbStallLongestUs), boolean(data.usbStallActive),
                static_cast<unsigned long>(data.usbInterruptRaw), static_cast<unsigned long>(data.usbInterruptEnable),
                static_cast<unsigned long>(data.usbInFifoState), static_cast<unsigned long>(data.usbEndpoint),
                boolean(data.usbConnected))) { error(id, entry->name, "output_full"); return; }
        break;
    }
    case Command::CONFIG:
        std::snprintf(output_, sizeof(output_),
            "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"ok\":true,\"address\":%u,\"baud\":%lu,\"format\":\"%s\",\"response_timeout_us\":%lu,\"reply_gap_us\":%lu,\"gap15_us\":%lu,\"gap35_us\":%lu,\"stale_after_ms\":%lu,\"ready\":%s,\"timing_qualified\":%s,\"device_settings\":\"%s\",\"cache_off_supported\":%s,\"sample_gap_limit_us\":%lu,\"cached_identity_id\":%lu,\"cached_identity_address\":%u,\"cached_identity_generation\":%lu,\"cached_config_id\":%lu,\"cached_config_address\":%u,\"cached_config_generation\":%lu,\"binding_generation\":%lu}",
            static_cast<unsigned long>(id), entry->name, data.address, static_cast<unsigned long>(data.baud),
            host_.hostSerial ? (data.serial.activeKnown ? formatName(data.serial.active.format) : "unknown") : "8N1",
            static_cast<unsigned long>(data.responseTimeoutUs), static_cast<unsigned long>(data.replyGapUs),
            static_cast<unsigned long>(data.gap15Us), static_cast<unsigned long>(data.gap35Us),
            static_cast<unsigned long>(data.staleAfterMs), boolean(data.ready), boolean(data.timingQualified),
            data.cachedConfigId ? "cached" : "unknown", boolean(data.cacheOffSupported), static_cast<unsigned long>(data.sampleGapLimitUs),
            static_cast<unsigned long>(data.cachedIdentityId), data.cachedIdentityAddress, static_cast<unsigned long>(data.cachedIdentityGeneration),
            static_cast<unsigned long>(data.cachedConfigId), data.cachedConfigAddress, static_cast<unsigned long>(data.cachedConfigGeneration),
            static_cast<unsigned long>(data.bindingGeneration));
        break;
    case Command::STATUS: {
        char subdivision[8] = "null";
        if (data.lc57SubdivisionKnown) std::snprintf(subdivision, sizeof(subdivision), "%u", data.lc57Subdivision);
        char version[8] = "null";
        if (data.tl57VersionKnown) std::snprintf(version, sizeof(version), "%u", data.tl57Version);
        std::snprintf(output_, sizeof(output_),
            "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"status\",\"ok\":true,\"uptime_ms\":%llu,\"ready\":%s,\"timing_qualified\":%s,\"busy\":%s,\"transmit_enabled\":%s,\"recovery_required\":%s,\"phase\":\"%s\",\"transport\":\"%s\",\"codec\":\"%s\",\"detail\":%ld,\"frame_error\":%u,\"last_probe_known\":%s,\"last_probe_ok\":%s,\"probe_address\":%s,\"model_address\":%s,\"raw_model\":%s,\"age_ms\":%s,\"stale_after_ms\":%lu,\"lc57_probe\":{\"known\":%s,\"responsive\":%s,\"address\":%u,\"generation\":%lu,\"operation_id\":%lu,\"raw_subdivision\":%s},\"tl57_probe\":{\"known\":%s,\"responsive\":%s,\"address\":%u,\"generation\":%lu,\"operation_id\":%lu,\"raw_version\":%s}}",
            static_cast<unsigned long>(id), static_cast<unsigned long long>(data.uptimeMs), boolean(data.ready), boolean(data.timingQualified),
            boolean(data.busy), boolean(data.transmitEnabled), boolean(data.recoveryRequired), Rtu::phaseName(data.phase), Rtu::reasonName(data.transport),
            data.codecChecked ? MotorControlRS::errToString(data.codec.code) : "NOT_CHECKED",
            data.codecChecked ? static_cast<long>(data.codec.detail) : 0L,
            data.codecChecked ? static_cast<unsigned>(data.frameError) : 0U,
            boolean(data.probeKnown), boolean(data.probeKnown && data.probeOk), probeAddress, modelAddress, rawModel, age, static_cast<unsigned long>(data.staleAfterMs),
            boolean(data.lc57ProbeKnown), boolean(data.lc57ProbeResponsive), data.lc57ProbeAddress,
            static_cast<unsigned long>(data.lc57ProbeGeneration), static_cast<unsigned long>(data.lc57ProbeOperationId), subdivision,
            boolean(data.tl57ProbeKnown), boolean(data.tl57ProbeResponsive), data.tl57ProbeAddress,
            static_cast<unsigned long>(data.tl57ProbeGeneration), static_cast<unsigned long>(data.tl57ProbeOperationId), version);
        break;
    }
    case Command::HEALTH: {
        const char* communication = !data.ready ? "unavailable" : data.recoveryRequired ? "failed" :
            !data.probeKnown ? "unknown" : !data.probeOk ? "failed" : !data.observedEarliestUs ? "unknown" :
            data.staleAfterMs && data.ageMs > data.staleAfterMs ? "stale" : "current";
        MotorControlRS::ReadTarget target; target.id = data.address; target.address = data.address; target.generation = data.bindingGeneration;
        if (data.communicationKnown && data.ready && !data.recoveryRequired) {
            communication = !sameTarget(data.communicationTarget, target) || data.nowUs < data.communicationEarliestUs ? "unknown" :
                data.staleAfterMs && data.nowUs - data.communicationEarliestUs > static_cast<uint64_t>(data.staleAfterMs) * 1000 ? "stale" : "current";
        }
        const StateCache::Block* motion = data.stateCache ? &data.stateCache->blocks[0] : nullptr;
        const bool motionFresh = motion && fresh(*motion, target, data.nowUs, static_cast<uint64_t>(data.staleAfterMs) * 1000);
        const char* alarms = !motionFresh ? "unknown" : motion->value.alarmFlag ||
            (motion->value.rawAlarm >= 1 && motion->value.rawAlarm <= 5) ? "present" :
            motion->value.rawAlarm == 0 ? "clear" : "unknown";
        std::snprintf(output_, sizeof(output_),
            "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"health\",\"ok\":true,\"communication\":\"%s\",\"probe_address\":%s,\"model_address\":%s,\"age_ms\":%s,\"stale_after_ms\":%lu,\"readiness\":\"unknown\",\"alarms\":\"%s\",\"state\":\"%s\",\"identity\":\"%s\"}",
            static_cast<unsigned long>(id), communication, probeAddress, modelAddress, age, static_cast<unsigned long>(data.staleAfterMs), alarms, motionFresh ? "observed" : "unknown", data.probeKnown && data.probeOk ? "responder_only" : "unknown");
        break;
    }
    case Command::STATS: {
        char rxError[192] = "null";
        if (data.rxErrorBits) {
            char discarded[5] = "null";
            if (data.rxErrorFifoBytes == 1)
                std::snprintf(discarded, sizeof(discarded), "%u", static_cast<unsigned>(data.rxErrorDiscardedByte));
            std::snprintf(rxError, sizeof(rxError),
                "{\"at_us\":%llu,\"bits\":%lu,\"gap_us\":%lu,\"fifo_bytes\":%u,\"pending_bytes\":%u,\"discarded_byte\":%s,\"transmitting\":%s}",
                static_cast<unsigned long long>(data.rxErrorAtUs), static_cast<unsigned long>(data.rxErrorBits),
                static_cast<unsigned long>(data.rxErrorGapUs), data.rxErrorFifoBytes, data.rxErrorPendingBytes,
                discarded, boolean(data.rxErrorTransmitting));
        }
        std::snprintf(output_, sizeof(output_),
            "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"stats\",\"ok\":true,\"started\":%lu,\"frames\":%lu,\"failed\":%lu,\"timeouts\":%lu,\"cancelled\":%lu,\"rx_bytes\":%lu,\"discarded\":%lu,\"echo_bytes\":%lu,\"trace_overwritten\":%lu,\"max_poll_gap_us\":%llu,\"capture_faults\":%lu,\"rx_errors\":%lu,\"sample_gap_exceeded\":%s,\"cache_interrupted\":%s,\"first_rx_error\":%s}",
            static_cast<unsigned long>(id), static_cast<unsigned long>(data.stats.started), static_cast<unsigned long>(data.stats.frames),
            static_cast<unsigned long>(data.stats.failed), static_cast<unsigned long>(data.stats.timeouts), static_cast<unsigned long>(data.stats.cancelled),
            static_cast<unsigned long>(data.stats.rxBytes), static_cast<unsigned long>(data.stats.discarded), static_cast<unsigned long>(data.stats.echoBytes), static_cast<unsigned long>(data.stats.traceOverwritten),
            static_cast<unsigned long long>(data.maxPollGapUs), static_cast<unsigned long>(data.captureFaults), static_cast<unsigned long>(data.rxErrors), boolean(data.sampleGapExceeded), boolean(data.cacheInterrupted), rxError);
        break;
    }
    case Command::MEMORY:
        std::snprintf(output_, sizeof(output_),
            "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"memory\",\"ok\":true,\"valid\":%s,\"internal_free\":%lu,\"internal_min\":%lu,\"internal_largest\":%lu,\"psram_free\":%lu,\"psram_min\":%lu,\"psram_largest\":%lu,\"stack_free_bytes\":%lu}",
            static_cast<unsigned long>(id), boolean(data.memoryValid), static_cast<unsigned long>(data.internalFree), static_cast<unsigned long>(data.internalMin),
            static_cast<unsigned long>(data.internalLargest), static_cast<unsigned long>(data.psramFree), static_cast<unsigned long>(data.psramMin),
            static_cast<unsigned long>(data.psramLargest), static_cast<unsigned long>(data.stackFreeBytes));
        break;
    default: error(id, entry->name, "unavailable"); return;
    }
    if (entry->command == Command::STATUS || entry->command == Command::HEALTH) {
        std::size_t used = std::strlen(output_);
        if (!used || output_[used - 1] != '}') { error(id, entry->name, "output_full"); return; }
        --used;
        if (!stateCache(output_, sizeof(output_), used, data) || !append(output_, sizeof(output_), used, "}")) {
            error(id, entry->name, "output_full"); return;
        }
    }
    if (host_.hostSerial && (entry->command == Command::STATUS || entry->command == Command::CONFIG)) {
        std::size_t used = std::strlen(output_);
        setReportSerial(data.serial.activeKnown ? &data.serial.active : nullptr, data.serial.activeKnown ? data.serial.generation : 0);
        if (!appendReportSerial(used)) { error(id, entry->name, "output_full"); return; }
    }
    emit();
}

// Formats a completed result into its command's untransferred slot and marks
// the slot transferred. Callers keep their own serial and readiness guards.
template<class Formatter>
bool Console::reportSlot(uint32_t id, uint32_t operationId, Formatter format) noexcept {
    for (auto& item : outstanding_) if (item.commandId == id && item.operationId == operationId && !item.transferred) {
        outputFormat_ = item.format;
        syntax_ = helpCommand_ = nullptr;
        if (!format()) return false;
        // A successful immediate emit may already have cleared this slot.
        if (item.operationId == operationId) item.transferred = true;
        return true;
    }
    return false;
}

bool Console::reportProbe(uint32_t id, uint8_t address, uint32_t operationId, const ProbeResult& result,
                          const HostTuple* tuple, uint32_t serialGeneration) noexcept {
    setReportSerial(tuple, serialGeneration);
    if (outputPending()) return false;
    return reportSlot(id, operationId, [&] { return formatProbe(id, id, address, operationId, result, false); });
}

bool Console::formatProbe(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
                          const ProbeResult& result, bool inspection) noexcept {
    if (result.broadcast) return formatBroadcast(id, commandId, operationId, result, inspection);
    // An exception example is ok once its reply is classified: a documented or
    // other exception code, or a normal reply of the expected size.
    const bool example = result.exceptionRead != 0;
    const bool ok = result.transport.reason == Rtu::Reason::FRAME && result.codecChecked &&
        (example ? result.exceptionReplyKnown : result.codec.isOk());
    const auto window = Ess::exceptionReadWindow(static_cast<Ess::ExceptionRead>(result.exceptionRead));
    const uint64_t duration = result.transport.endedUs >= result.transport.startedUs ? result.transport.endedUs - result.transport.startedUs : 0;
    char model[8] = "null";
    char txHex[PROBE_TX_CAPACITY * 2 + 1], rxHex[PROBE_RX_CAPACITY * 2 + 1];
    hex(result.tx, result.txLength, txHex, sizeof(txHex));
    hex(result.rx, result.rxLength, rxHex, sizeof(rxHex));
    const bool truncated = result.transport.rxTruncated || result.txLength > PROBE_TX_CAPACITY || result.rxLength > PROBE_RX_CAPACITY ||
        (!result.tx && result.txLength) || (!result.rx && result.rxLength);
    const bool fixedRead = result.captureRead || result.experimentRead || example;
    if (ok && !fixedRead) std::snprintf(model, sizeof(model), "%u", result.rawModel);
    const char* command = result.captureRead ? "capture-read" : result.experimentRead ? "experiment-read" :
        example ? "read-exception" : "probe";
    const int written = std::snprintf(output_, sizeof(output_),
        "{\"type\":\"%s\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"command_id\":%lu,\"operation_id\":%lu,\"ok\":%s,\"address\":%u,\"outcome\":\"%s\",\"execution_unknown\":%s,\"cancellation\":\"%s\",\"transport\":\"%s\",\"codec\":\"%s\",\"detail\":%ld,\"frame_error\":%u,\"raw_model\":%s,\"capture_read\":%s,\"register_start\":%u,\"register_count\":%u,\"duration_us\":%llu,\"tx_bytes\":%u,\"rx_bytes\":%u,\"identity\":\"%s\",\"tx_hex\":\"%s\",\"rx_hex\":\"%s\",\"raw_truncated\":%s,\"timing_valid\":%s,\"tx_uncertainty_us\":%lu,\"max_rx_uncertainty_us\":%lu,\"tx_end_us\":%llu,\"first_rx_start_us\":%llu,\"observed_earliest_us\":%llu,\"observed_latest_us\":%llu,\"delivered_us\":%llu}",
        inspection ? "reply" : result.captureRead ? "capture_read" : result.experimentRead ? "experiment_read" :
        example ? "exception_read" : "probe", static_cast<unsigned long>(id), inspection ? "result" : command,
        static_cast<unsigned long>(commandId), static_cast<unsigned long>(operationId), boolean(ok), address,
        outcomeName(result.outcome), boolean(result.executionUnknown), cancellationName(result.cancellation),
        Rtu::reasonName(result.transport.reason), result.codecChecked ? MotorControlRS::errToString(result.codec.code) : "NOT_CHECKED",
        result.codecChecked ? static_cast<long>(result.codec.detail) : 0L,
        result.codecChecked ? static_cast<unsigned>(result.frameError) : 0U, model, boolean(result.captureRead),
        result.captureRead ? CAPTURE_FIRST : result.experimentRead ? EXPERIMENT_FIRST : example ? window.start : 0U,
        result.captureRead ? CAPTURE_WORDS : result.experimentRead ? EXPERIMENT_WORDS : example ? window.count : 1U,
        static_cast<unsigned long long>(duration),
        result.transport.txAccepted, result.transport.rxLength, fixedRead ? "not_requested" : ok ? "responder_only" : "unknown", txHex, rxHex, boolean(truncated), boolean(result.timingValid),
        static_cast<unsigned long>(result.txUncertaintyUs), static_cast<unsigned long>(result.maxRxUncertaintyUs),
        static_cast<unsigned long long>(result.txEndUs), static_cast<unsigned long long>(result.firstRxStartUs),
        static_cast<unsigned long long>(result.observedEarliestUs), static_cast<unsigned long long>(result.observedLatestUs),
        static_cast<unsigned long long>(result.deliveredUs));
    if (written < 0 || static_cast<std::size_t>(written) >= sizeof(output_)) {
        error(id, inspection ? "result" : command, "output_full");
        if (!inspection) { if (outputPending_) pendingTerminalOperation_ = operationId; else untrack(operationId); }
        return true;
    }
    std::size_t used = static_cast<std::size_t>(written);
    --used;
    const bool exception = result.transport.reason==Rtu::Reason::FRAME && result.codecChecked && result.codec.code==MotorControlRS::Err::EXCEPTION;
    // D8 experiment: words only from a checked reply, else the raw exception code.
    if (result.experimentRead) {
        const bool words = ok && result.wordsKnown;
        if (!append(output_, sizeof(output_), used, ",\"experiment_read\":true,\"decision\":\"D8\",\"words\":"))
            return false;
        if (!(words ? append(output_, sizeof(output_), used, "[%u,%u]", result.words[0], result.words[1]) :
                      append(output_, sizeof(output_), used, "null"))) return false;
        if (!(exception ? append(output_, sizeof(output_), used, ",\"exception_code\":%ld", static_cast<long>(result.codec.detail)) :
                          append(output_, sizeof(output_), used, ",\"exception_code\":null"))) return false;
    }
    // Exception example: the classified answer only; a normal reply's values are not kept.
    if (example) {
        const auto& reply = result.exceptionReply;
        const bool code = ok && reply.outcome == Ess::ExceptionReadOutcome::EXCEPTION;
        const bool normal = ok && reply.outcome == Ess::ExceptionReadOutcome::NORMAL_REPLY;
        if (!append(output_, sizeof(output_), used, ",\"exception_read\":true,\"request\":\"%s\",\"documented_code\":%u,\"reply\":\"%s\"",
                exceptionRequestName(result.exceptionRead), static_cast<unsigned>(result.exceptionRead),
                code ? "exception" : normal ? "normal_reply" : "none")) return false;
        if (!(code ? append(output_, sizeof(output_), used, ",\"exception_code\":%u,\"documented\":%s",
                         static_cast<unsigned>(reply.code), boolean(reply.documented)) :
                     append(output_, sizeof(output_), used, ",\"exception_code\":null,\"documented\":null"))) return false;
        if (!(normal ? append(output_, sizeof(output_), used, ",\"byte_count\":%u", static_cast<unsigned>(reply.byteCount)) :
                       append(output_, sizeof(output_), used, ",\"byte_count\":null"))) return false;
    }
    if(!append(output_,sizeof(output_),used,",\"confidence\":\"%s\",\"manufacturer_confirmed\":false,\"exact_model_confirmed\":false,\"collision_excluded\":false}",
        fixedRead?"not_requested":ok?"responder_model_unresolved":exception?"responder_only":"none")) return false;
    if (!appendReportSerial(used)) return false;
    emit(inspection ? 0 : operationId);
    return true;
}

const char* broadcastName(BroadcastFrame frame) noexcept {
    switch (frame) {
    case BroadcastFrame::ACCEL_300: return "accel_300";
    case BroadcastFrame::ACCEL_301: return "accel_301";
    case BroadcastFrame::RELATIVE_START: return "start_relative";
    case BroadcastFrame::STOP_NORMAL: return "stop_normal";
    case BroadcastFrame::STOP_FAST: return "stop_fast";
    case BroadcastFrame::UNREAD_PROBE: return "probe";
    case BroadcastFrame::UNREAD_BAUD_115200: return "baud_115200";
    case BroadcastFrame::UNREAD_SAVE: return "save";
    }
    return "unknown";
}

bool Console::formatBroadcast(uint32_t id, uint32_t commandId, uint32_t operationId,
                              const ProbeResult& result, bool inspection) noexcept {
    // SENT means the frame left and the silent window stayed quiet. It never
    // confirms that any drive applied it; every drive is read back by unicast.
    // An unread unicast frame is ok once it left whole and its window closed;
    // heard bytes are evidence only, never a reply.
    const bool unread = unreadFrame(result.broadcastFrame);
    const char* name = unread ? "unconfirmed" : "broadcast";
    const bool ok = unread ? result.transport.txComplete && (result.transport.reason == Rtu::Reason::SILENT ||
        result.transport.reason == Rtu::Reason::UNEXPECTED_RX) : result.outcome == Rtu::Outcome::SENT;
    char txHex[PROBE_TX_CAPACITY * 2 + 1], rxHex[PROBE_RX_CAPACITY * 2 + 1];
    hex(result.tx, result.txLength, txHex, sizeof(txHex));
    hex(result.rx, result.rxLength, rxHex, sizeof(rxHex));
    const bool truncated = result.transport.rxTruncated || result.txLength > PROBE_TX_CAPACITY ||
        result.rxLength > PROBE_RX_CAPACITY || (!result.tx && result.txLength) || (!result.rx && result.rxLength);
    const int written = std::snprintf(output_, sizeof(output_),
        "{\"type\":\"%s\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"command_id\":%lu,\"operation_id\":%lu,\"ok\":%s,\"address\":%u,\"frame\":\"%s\",\"outcome\":\"%s\",\"confirmed\":false,\"execution_unknown\":%s,\"cancellation\":\"%s\",\"transport\":\"%s\",\"window_us\":%lu,\"tx_bytes\":%u,\"rx_bytes\":%u,\"tx_hex\":\"%s\",\"rx_hex\":\"%s\",\"raw_truncated\":%s,\"started_us\":%llu,\"tx_end_us\":%llu,\"tx_uncertainty_us\":%lu,\"first_rx_start_us\":%llu,\"max_rx_uncertainty_us\":%lu,\"ended_us\":%llu,\"delivered_us\":%llu}",
        inspection ? "reply" : name, static_cast<unsigned long>(id), inspection ? "result" : name,
        static_cast<unsigned long>(commandId), static_cast<unsigned long>(operationId),
        boolean(ok), static_cast<unsigned>(result.broadcastAddress), broadcastName(result.broadcastFrame), outcomeName(result.outcome),
        boolean(result.executionUnknown), cancellationName(result.cancellation), Rtu::reasonName(result.transport.reason),
        static_cast<unsigned long>(result.silenceUs), result.transport.txAccepted, result.transport.rxLength,
        txHex, rxHex, boolean(truncated), static_cast<unsigned long long>(result.transport.startedUs),
        static_cast<unsigned long long>(result.txEndUs), static_cast<unsigned long>(result.txUncertaintyUs),
        static_cast<unsigned long long>(result.firstRxStartUs), static_cast<unsigned long>(result.maxRxUncertaintyUs),
        static_cast<unsigned long long>(result.transport.endedUs), static_cast<unsigned long long>(result.deliveredUs));
    if (written < 0 || static_cast<std::size_t>(written) >= sizeof(output_)) {
        error(id, inspection ? "result" : name, "output_full");
        if (!inspection) { if (outputPending_) pendingTerminalOperation_ = operationId; else untrack(operationId); }
        return true;
    }
    std::size_t used = static_cast<std::size_t>(written);
    if (!appendReportSerial(used)) return false;
    emit(inspection ? 0 : operationId);
    return true;
}

bool Console::reportRecovery(uint32_t id, uint32_t operationId, const Rtu::RecoveryResult& result,
                             const HostTuple* tuple, uint32_t serialGeneration) noexcept {
    setReportSerial(tuple, serialGeneration);
    if (outputPending()) return false;
    return reportSlot(id, operationId, [&] { return formatRecovery(id, id, operationId, result, false); });
}

bool Console::reportAction(uint32_t id, uint32_t operationId, const Ess::ActionContext& context, bool interruptedByStop,
                           const HostTuple* tuple, uint32_t serialGeneration) noexcept {
    setReportSerial(tuple, serialGeneration);
    if (outputPending() || context.operationId != operationId ||
        (context.state != Core::ActionState::SUCCEEDED && context.state != Core::ActionState::FAILED)) return false;
    for (auto& item : outstanding_) if (item.commandId == id && item.operationId == operationId && !item.transferred) {
        outputFormat_ = item.format;
        syntax_=helpCommand_=nullptr;
        ResultView view;
        if (context.request.kind == Core::ActionKind::STOP && host_.result)
            host_.result(host_.context, operationId, view);
        if (!formatAction(id, id, operationId, context, false, interruptedByStop, &view)) return false;
        // A successful immediate emit may already have cleared this slot.
        if (item.operationId == operationId) item.transferred = true;
        return true;
    }
    return false;
}

bool Console::reportDriver(uint32_t id, uint32_t operationId, const Ess::DriverContext& context,
                           const HostTuple* tuple, uint32_t serialGeneration) noexcept {
    setReportSerial(tuple, serialGeneration);
    if (outputPending() || context.operationId != operationId ||
        (context.state != Core::ReadState::SUCCEEDED && context.state != Core::ReadState::FAILED)) return false;
    return reportSlot(id, operationId, [&] { return formatDriver(id, id, operationId, context, false); });
}

bool Console::formatDriver(uint32_t id, uint32_t commandId, uint32_t operationId,
                           const Ess::DriverContext& c, bool inspection) noexcept {
    std::size_t used = 0;
    const bool io = c.group == Ess::DriverGroup::IO;
    const bool segment = c.group >= Ess::DriverGroup::POSITION_SEGMENT && c.group <= Ess::DriverGroup::SEGMENT_START_SPEED;
    const bool control = c.group == Ess::DriverGroup::CONTROL_SETTINGS;
    const bool tuning = Ess::isTuningGroup(c.group);
    const bool position = c.group == Ess::DriverGroup::POSITION_START_SPEED;
    const bool auxiliary = c.group == Ess::DriverGroup::HOMING_AUXILIARY;
    const char* command = auxiliary ? "home-auxiliary" : position ? "motion-profile-start-speed" : tuning ? "tuning" : control ? "control" : segment ? "segment" : io ? "io" : "driver";
    const uint64_t stationaryUntil = Ess::driverWriteDeadline(c);
    if (!append(output_, sizeof(output_), used,
        "{\"type\":\"%s\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"command_id\":%lu,\"operation_id\":%lu,\"driver\":true,\"driver_kind\":\"%s\",\"ok\":%s,\"state\":\"%s\",\"outcome\":\"%s\",\"status\":\"%s\",\"detail\":%ld,\"target\":%lu,\"address\":%u,\"generation\":%lu,\"configuration_generation\":%lu,\"started_us\":%llu,\"deadline_us\":%llu,\"stationary_valid_until_us\":%llu,\"serviced_us\":%llu,\"completed_steps\":%u,\"fields\":%u,\"effects\":%u,\"uncertain\":%s,\"atomic\":false,\"active_settings_known\":false,\"progress_columns\":[\"field\",\"register\",\"previous\",\"requested\",\"acknowledged\",\"readback_known\",\"readback\",\"active_known\",\"active\",\"execution\"],\"progress\":[",
        inspection ? "reply" : command, static_cast<unsigned long>(id), inspection ? "result" : command,
        static_cast<unsigned long>(commandId), static_cast<unsigned long>(operationId), c.kind == Ess::DriverKind::READ ? "read" : "update",
        boolean(c.state == Core::ReadState::SUCCEEDED), readState(c.state), driverOutcome(c.outcome), Core::errToString(c.status.code), static_cast<long>(c.status.detail),
        static_cast<unsigned long>(c.target.id), c.target.address, static_cast<unsigned long>(c.target.generation), static_cast<unsigned long>(c.configurationGeneration),
        static_cast<unsigned long long>(c.startedUs), static_cast<unsigned long long>(c.deadlineUs), static_cast<unsigned long long>(stationaryUntil), static_cast<unsigned long long>(c.servicedUs),
        c.completedSteps, c.request.fields, c.effects, boolean(c.uncertain))) return false;
    // Additional policy fields follow progress/evidence; bounded rows stay shared.
    bool comma = false;
    for (const auto& p : c.progress) if (p.selected) {
        if (!append(output_, sizeof(output_), used, "%s[%u,%u,%u,%u,%s,%s,%u,%s,%u,\"%s\"]", comma ? "," : "",
            static_cast<unsigned>(p.field), p.reg, p.previous, p.requested, boolean(p.acknowledged), boolean(p.readbackKnown), p.readback,
            boolean(p.activeKnown), p.active, executionName(p.execution))) return false;
        comma = true;
    }
    // Soft-limit pairs (wired bench 10): both words of each selected pair; the
    // progress row above carries the first (high) word.
    if (!append(output_, sizeof(output_), used, "],\"pair_words\":[")) return false;
    comma = false;
    for (const auto& p : c.progress) if (p.selected && p.pair) {
        if (!append(output_, sizeof(output_), used, "%s[%u,%u,%u,%u,%u,%u,%u]", comma ? "," : "", static_cast<unsigned>(p.field),
            p.previousWords[0], p.previousWords[1], p.requestedWords[0], p.requestedWords[1],
            p.readbackWords[0], p.readbackWords[1])) return false;
        comma = true;
    }
    if (!append(output_, sizeof(output_), used,
        "],\"evidence_columns\":[\"step\",\"register\",\"count\",\"write\",\"event\",\"raw_hex\",\"received_length\",\"tx_accepted\",\"tx_complete\",\"response_confirmed\",\"qualified\",\"execution_unknown\",\"earliest_us\",\"latest_us\",\"delivered_us\",\"transport_detail\",\"status\",\"detail\",\"frame_error\",\"attempted_us\"],\"evidence\":[")) return false;
    comma = false;
    for (std::size_t i = 0; i < Ess::DRIVER_MAX_STEPS; ++i) {
        const auto& e = c.observations[i];
        if (!e.count) continue;
        char raw[Ess::DRIVER_MAX_REPLY_BYTES * 2 + 1]; hex(e.raw, e.length, raw, sizeof(raw));
        if (!append(output_, sizeof(output_), used,
            "%s[%u,%u,%u,%s,%u,\"%s\",%u,%u,%s,%s,%s,%s,%llu,%llu,%llu,%ld,\"%s\",%ld,%u,%llu]",
            comma ? "," : "", e.step, e.reg, e.count, boolean(e.write), static_cast<unsigned>(e.event), raw,
            static_cast<unsigned>(e.receivedLength), static_cast<unsigned>(e.txAccepted), boolean(e.txComplete), boolean(e.responseConfirmed),
            boolean(e.qualified), boolean(e.executionUnknown), static_cast<unsigned long long>(e.earliestUs),
            static_cast<unsigned long long>(e.latestUs), static_cast<unsigned long long>(e.deliveredUs), static_cast<long>(e.transportDetail),
            Core::errToString(e.status.code), static_cast<long>(e.status.detail), static_cast<unsigned>(e.frameError), static_cast<unsigned long long>(e.attemptedUs))) return false;
        comma = true;
    }
    if (!append(output_, sizeof(output_), used, "],\"observation\":")) return false;
    if (c.kind == Ess::DriverKind::READ && Ess::getDriver(c, driverView_)) {
        if (position || auxiliary) {
            if (!append(output_, sizeof(output_), used, "{\"raw\":[%u],\"known_fields\":%u}", driverView_.raw[0], driverView_.knownFields)) return false;
        } else if (io) {
            const auto& v = driverView_;
            if (!append(output_, sizeof(output_), used, "{\"raw\":[%u,%u,%u,%u,%u,%u,%u,%u,%u],\"known_fields\":%u,\"unknown_input_polarity_bits\":%u,\"unknown_output_polarity_bits\":%u,\"unknown_custom_output_bits\":%u}",
                v.raw[7], v.raw[8], v.raw[9], v.raw[10], v.raw[11], v.raw[12], v.raw[13], v.raw[14], v.raw[15], v.knownFields,
                v.raw[7] & ~15U, v.raw[12] & ~3U, v.raw[15] & ~3U)) return false;
        } else if (segment) {
            Ess::SegmentObservation typed;
            if (!Ess::getSegment(c, typed)) return false;
            const auto& v = driverView_;
            if (!append(output_, sizeof(output_), used, "{\"raw\":[%u,%u,%u,%u,%u],\"known_fields\":%u,\"paired_write_supported\":false,\"signed_encoding\":\"unresolved\",\"active_settings_known\":false}",
                v.raw[0], v.raw[1], v.raw[2], v.raw[3], v.raw[4], v.knownFields)) return false;
        } else if (tuning) {
            Ess::TuningObservation typed;
            if (!Ess::getTuning(c,typed)) return false;
            if (!append(output_,sizeof(output_),used,"{\"raw\":[")) return false;
            for (uint8_t i=0;i<typed.count;++i)
                if (!append(output_,sizeof(output_),used,"%s%u",i?",":"",typed.raw[i])) return false;
            if (!append(output_,sizeof(output_),used,"],\"known_fields\":%u,\"native_units_only\":true,\"physical_scaling_known\":false,\"active_settings_known\":false}",typed.knownFields)) return false;
        } else if (control) {
            Ess::ControlObservation typed;
            if (!Ess::getControl(c, typed)) return false;
            const auto& v = typed;
            if (!append(output_, sizeof(output_), used,
                "{\"raw\":[%u,%u,%u,%u,%u,%u,%u,%u],\"known_fields\":%u,\"algorithm_known\":%s,\"encoder_scale_usable\":%s,\"encoder_resolution\":%u,\"maximum_effective_current_ma\":%u,\"closed_maximum_percent\":%u,\"closed_base_percent\":%u,\"open_maximum_percent\":%u,\"lock_percent\":%u,\"lock_delay_ms\":%u,\"current_percent_base\":\"unresolved\",\"active_settings_known\":false}",
                v.raw[0], v.raw[1], v.raw[2], v.raw[3], v.raw[4], v.raw[5], v.raw[6], v.raw[7], v.knownFields,
                boolean(v.algorithmKnown), boolean(v.encoderScaleUsable), v.encoderResolution, v.maximumEffectiveCurrentMa,
                v.closedMaximumPercent, v.closedBasePercent, v.openMaximumPercent, v.lockPercent, v.lockDelayMs)) return false;
        } else {
        const auto& v = driverView_;
        // Signed limits only for the promoted claim (order 0, wired bench 10 E3); raw words always.
        if (!append(output_, sizeof(output_), used,
            "{\"raw\":[%u,%u,%u,%u,%u,%u,%u],\"known_fields\":%u,\"positive_words\":[%u,%u],\"negative_words\":[%u,%u],\"pair_known\":%s,\"positive_bits\":%lu,\"negative_bits\":%lu,\"signed_limits\":\"%s\",\"native_scale\":\"%s\",\"limits_decoded\":%s,\"positive_limit\":%ld,\"negative_limit\":%ld}",
            v.raw[0], v.raw[1], v.raw[2], v.raw[3], v.raw[4], v.raw[5], v.raw[6], v.knownFields,
            v.positiveWords[0], v.positiveWords[1], v.negativeWords[0], v.negativeWords[1], boolean(v.pairKnown),
            static_cast<unsigned long>(v.positiveBits), static_cast<unsigned long>(v.negativeBits),
            v.limitsDecoded ? "measured_order_0" : "unresolved", v.limitsDecoded ? "position_increments" : "unresolved",
            boolean(v.limitsDecoded), static_cast<long>(v.positiveLimit), static_cast<long>(v.negativeLimit))) return false;
        }
    } else if (!append(output_, sizeof(output_), used, "null")) return false;
    if (position || auxiliary) {
        if (!append(output_, sizeof(output_), used, auxiliary ? ",\"requested_choice\":%u,\"active_policy_qualified\":false" :
            ",\"requested_native\":%u,\"physical_scaling_known\":false",
            auxiliary ? static_cast<uint16_t>(c.request.homingAuxiliary) : c.request.positionStartSpeed)) return false;
        const auto& prior = c.prerequisites.previous;
        const auto& e = prior.provenance[0];
        char raw[Ess::DRIVER_MAX_REPLY_BYTES * 2 + 1]; hex(e.raw, e.length, raw, sizeof(raw));
        if (!append(output_, sizeof(output_), used,
            ",\"prior\":{\"operation_id\":%lu,\"raw\":%u,\"known_fields\":%u,\"raw_hex\":\"%s\",\"attempted_us\":%llu,\"earliest_us\":%llu,\"latest_us\":%llu,\"delivered_us\":%llu}",
            static_cast<unsigned long>(prior.operationId), prior.raw[0], prior.knownFields, raw,
            static_cast<unsigned long long>(e.attemptedUs), static_cast<unsigned long long>(e.earliestUs),
            static_cast<unsigned long long>(e.latestUs), static_cast<unsigned long long>(e.deliveredUs))) return false;
        // Revalidation after the prior read names why no FC06 followed.
        if (c.outcome == Ess::DriverOutcome::UPDATE_NOT_ADMITTED && c.status.msg && *c.status.msg &&
            !append(output_, sizeof(output_), used, ",\"reason\":\"%s\"", c.status.msg)) return false;
    }
    if (!append(output_, sizeof(output_), used, ",\"driver_group\":\"%s\",\"echo_readback_policy\":%s,\"settlement\":\"%s\"}",
        auxiliary ? "homing_auxiliary" : position ? "position_start_speed" : tuning ? tuningName(c.group) : control ? "control_settings" : segment ? (c.group == Ess::DriverGroup::POSITION_SEGMENT ? "position_segment" : c.group == Ess::DriverGroup::SPEED_SEGMENT ? "speed_segment" : "segment_start_speed") : io ? "io" : "drive", boolean(c.prerequisites.allowEchoReadback), io || segment || control || tuning ? "stored_readback" : "checked_ack_readback")) return false;
    // Wired bench 15: the source read of a D7 exact restore (0 for none) and a
    // listed current candidate, from the retained update context.
    if ((control || tuning) && c.kind == Ess::DriverKind::UPDATE) {
        used -= 1;
        if (!append(output_, sizeof(output_), used, ",\"exact_restore_source\":%lu,\"listed_current\":%s}",
            static_cast<unsigned long>(c.prerequisites.exactRestore ? c.prerequisites.restoreSource.operationId : 0),
            boolean(c.prerequisites.listedCurrentQualified))) return false;
    }
    // Index belongs to the retained request context, separately from host correlation.
    if (segment) {
        used -= 1;
        if (!append(output_, sizeof(output_), used, ",\"segment_index\":%u,\"execution_path\":\"external_input\",\"storage_capacity\":16,\"maximum_input_selections\":8}", c.request.segmentIndex)) return false;
    }
    if (!appendReportSerial(used)) return false;
    emit(inspection ? 0 : operationId); return true;
}

bool Console::formatAction(uint32_t id, uint32_t commandId, uint32_t operationId,
                           const Ess::ActionContext& context, bool inspection, bool interruptedByStop,
                           const ResultView* view) noexcept {
    std::size_t used = 0;
    const bool ok = context.state == Core::ActionState::SUCCEEDED && context.completion == Core::ActionCompletion::OBSERVED;
    char alarm[8] = "null", motion[8] = "null";
    if (context.observationKnown && context.request.kind != Core::ActionKind::CLEAR_POSITION) {
        std::snprintf(alarm, sizeof(alarm), "%u", context.rawAlarm);
        std::snprintf(motion, sizeof(motion), "%u", context.rawMotion);
    }
    bool fits = append(output_, sizeof(output_), used,
        "{\"type\":\"%s\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"command_id\":%lu,\"operation_id\":%lu,\"action_kind\":\"%s\",\"stop_policy\":%s,\"read_kind\":null,\"capture_read\":false,\"recovery\":false,\"ok\":%s,\"state\":\"%s\",\"outcome\":\"%s\",\"execution\":\"%s\",\"completion\":\"%s\",\"target\":%lu,\"address\":%u,\"generation\":%lu,\"started_us\":%llu,\"deadline_us\":%llu,\"serviced_us\":%llu,\"polls\":%u,\"observation_known\":%s,\"raw_alarm\":%s,\"raw_motion\":%s,\"write_evidence\":",
        inspection ? "reply" : "action", static_cast<unsigned long>(id), inspection ? "result" : motorCommand(context.request.kind),
        static_cast<unsigned long>(commandId), static_cast<unsigned long>(operationId), motorKind(context.request.kind), stopPolicy(context.request), boolean(ok),
        context.state == Core::ActionState::SUCCEEDED ? "succeeded" : "failed", motorOutcome(context.outcome), executionName(context.execution),
        context.completion == Core::ActionCompletion::OBSERVED ? "observed" : "not_observed",
        static_cast<unsigned long>(context.target.id), context.target.address, static_cast<unsigned long>(context.target.generation),
        static_cast<unsigned long long>(context.startedUs), static_cast<unsigned long long>(context.deadlineUs), static_cast<unsigned long long>(context.servicedUs),
        context.polls, boolean(context.observationKnown), alarm, motion) &&
        actionEvidence(output_, sizeof(output_), used, context.writeEvidence) && append(output_, sizeof(output_), used, ",\"last_observation\":") &&
        actionEvidence(output_, sizeof(output_), used, context.lastObservation) && append(output_, sizeof(output_), used, ",\"failure_evidence\":") &&
        actionEvidence(output_, sizeof(output_), used, context.failureEvidence) &&
        append(output_, sizeof(output_), used, ",\"interrupted_by_stop\":%s", boolean(interruptedByStop));
    if (context.request.kind == Core::ActionKind::CLEAR_POSITION) {
        char position[16] = "null", words[16] = "null";
        if (context.observationKnown) {
            std::snprintf(position, sizeof(position), "%lu", static_cast<unsigned long>(context.rawPosition));
            std::snprintf(words, sizeof(words), "[%u,%u]", context.rawPositionWords[0], context.rawPositionWords[1]);
        }
        fits = fits && append(output_, sizeof(output_), used, ",\"device_position\":%lld,\"position_clear_qualified\":%s,\"raw_position\":%s,\"raw_position_words\":%s",
            static_cast<long long>(context.request.devicePosition), boolean(context.request.positionClearQualified), position, words);
    }
    if (view && view->ordinaryStop)
        fits = fits && append(output_, sizeof(output_), used, ",\"replaced_operation_id\":%lu,\"stop_escalation\":%s",
            static_cast<unsigned long>(view->replacedOperationId), boolean(view->stopEscalation));
    fits = fits && stopRecoveryEvidence(output_, sizeof(output_), used, view) && append(output_, sizeof(output_), used, "}");
    if (!fits) return false; // Keep the complete host result available; never publish partial JSON.
    if (!appendReportSerial(used)) return false;
    emit(inspection ? 0 : operationId);
    return true;
}

bool Console::reportRead(uint32_t id, uint32_t operationId, const Ess::ReadContext& context,
                         const HostTuple* tuple, uint32_t serialGeneration) noexcept {
    setReportSerial(tuple, serialGeneration);
    if (outputPending() || context.operationId != operationId ||
        (context.state != MotorControlRS::ReadState::SUCCEEDED && context.state != MotorControlRS::ReadState::FAILED)) return false;
    return reportSlot(id, operationId, [&] { return formatRead(id, id, operationId, context, false); });
}

bool Console::reportHome(uint32_t id, uint32_t operationId, const Ess::HomeContext& context,
                         bool interruptedByStop, const HostTuple* tuple, uint32_t serialGeneration) noexcept {
    setReportSerial(tuple, serialGeneration);
    if (outputPending() || context.operationId != operationId ||
        (context.state != Core::ActionState::SUCCEEDED && context.state != Core::ActionState::FAILED)) return false;
    return reportSlot(id, operationId, [&] { return formatHome(id, id, operationId, context, false, interruptedByStop); });
}

bool Console::formatHome(uint32_t id, uint32_t commandId, uint32_t operationId,
                         const Ess::HomeContext& c, bool inspection, bool interruptedByStop) noexcept {
    std::size_t used = 0;
    if (!HomeConsole::formatResult(output_, sizeof(output_), used, id, commandId, operationId,
                                   c, inspection, interruptedByStop) || !appendReportSerial(used)) return false;
    emit(inspection ? 0 : operationId); return true;
}

bool Console::formatSimpleMotion(uint32_t id, const SimpleMotionView& view, bool inspection) noexcept {
    if (view.subdivisionOnly) {
        if (outputFormat_ == Format::HUMAN) {
            std::snprintf(output_, sizeof(output_), view.pending ?
                "Checking subdivision and stopped state (operation %lu)..." :
                "Subdivision failed (operation %lu).",
                static_cast<unsigned long>(view.operationId));
            if (!view.pending && view.ok) std::snprintf(output_, sizeof(output_),
                "Subdivision: %u. Checked readback.\n%sDetails: @1 result %lu.", view.subdivision,
                view.subdivisionVerified ? "Host angle scale updated. Current stationary position is the new session zero.\n" : "",
                static_cast<unsigned long>(view.operationId));
            if (!view.pending && !view.ok) std::snprintf(output_, sizeof(output_),
                "Subdivision failed (operation %lu): %s.\n%sDetails: @1 result %lu; setting result %lu.",
                static_cast<unsigned long>(view.operationId), view.error,
                view.uncertain ? "Setting may have changed; do not repeat automatically.\n" : "",
                static_cast<unsigned long>(view.operationId), static_cast<unsigned long>(view.driverOperationId));
            emit(inspection || view.pending ? 0 : view.operationId, true); return true;
        }
        std::snprintf(output_, sizeof(output_),
            "{\"type\":\"%s\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"command_id\":%lu,\"operation_id\":%lu,\"driver_operation_id\":%lu,\"ok\":%s,\"pending\":%s,\"requested\":%u,\"readback\":%u,\"uncertain\":%s,\"status\":\"%s\"}",
            inspection ? "reply" : "subdivision", static_cast<unsigned long>(id), inspection ? "result" : "subdivision",
            static_cast<unsigned long>(view.commandId), static_cast<unsigned long>(view.operationId),
            static_cast<unsigned long>(view.driverOperationId), boolean(view.pending || view.ok), boolean(view.pending),
            view.requestedSubdivision, view.subdivision, boolean(view.uncertain), Core::errToString(view.status.code));
        emit(inspection || view.pending ? 0 : view.operationId); return true;
    }
    const auto* move = view.move;
    // An in-flight trigger has no settled evidence yet. Do not claim it was
    // unsent merely because the eventual result has not been published.
    const bool noMotionSent = !move || ((move->state == Core::ActionState::SUCCEEDED ||
        move->state == Core::ActionState::FAILED) && !move->triggerEvidence.txAccepted &&
        !move->triggerEvidence.executionUnknown);
    std::size_t used = 0;
    bool fits;
    if (view.settingsOnly) {
        char acceleration[16] = "null", deceleration[16] = "null";
        if (view.accelerationKnown) std::snprintf(acceleration,sizeof(acceleration),"%u",view.acceleration);
        if (view.decelerationKnown) std::snprintf(deceleration,sizeof(deceleration),"%u",view.deceleration);
        fits = append(output_,sizeof(output_),used,
            "{\"type\":\"motor_settings\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"settings\",\"command_id\":%lu,\"operation_id\":%lu,\"pending\":%s,\"ok\":%s,\"address\":%u,\"status\":\"%s\",\"desired\":{\"speed_rpm\":%u,\"acceleration\":%s,\"deceleration\":%s,\"steps_per_turn\":{\"numerator\":%lld,\"denominator\":%llu}},\"actual\":{\"config_known\":%s,\"subdivision\":%u,\"direction\":%u,\"direction_known\":%s,\"word_order\":%u,\"word_order_known\":%s,\"algorithm\":%u,\"algorithm_known\":%s,\"encoder_resolution\":%u,\"soft_limit_enable\":%u,\"soft_limit_known\":%s,\"profile_known\":%s,\"profile\":[%u,%u,%u,%u,%u,%u]},\"message\":\"",
            static_cast<unsigned long>(id),static_cast<unsigned long>(view.commandId),static_cast<unsigned long>(view.operationId),
            boolean(view.pending),boolean(view.pending || view.ok),view.address,Core::errToString(view.status.code),
            view.speedRpm,acceleration,deceleration,
            static_cast<long long>(view.scaleKnown ? view.stepsPerTurn.numerator : 0),static_cast<unsigned long long>(view.stepsPerTurn.denominator),
            boolean(view.configKnown),view.subdivision,view.direction,boolean(view.directionKnown),view.wordOrder,boolean(view.wordOrderKnown),
            view.algorithm,boolean(view.algorithmKnown),view.encoderResolution,view.softLimitEnable,boolean(view.softLimitKnown),
            boolean(view.profileKnown),view.profile[0],view.profile[1],view.profile[2],view.profile[3],view.profile[4],view.profile[5]);
    } else fits = append(output_,sizeof(output_),used,
        "{\"type\":\"simple_move\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"command_id\":%lu,\"operation_id\":%lu,\"move_operation_id\":%lu,\"address\":%u,\"ok\":%s,\"pending\":%s,\"state\":\"%s\",\"phase\":%u,\"outcome\":\"%s\",\"execution\":\"%s\",\"completion\":\"%s\",\"running_observed\":%s,\"uncertain\":%s,\"interrupted_by_stop\":%s,\"no_motion_sent\":%s,\"already_at_target\":%s,\"observation_known\":%s,\"raw_alarm\":%u,\"status\":\"%s\",\"detail\":%ld,\"message\":\"",
        static_cast<unsigned long>(id),view.relative ? "moveby" : "moveto",static_cast<unsigned long>(view.commandId),
        static_cast<unsigned long>(view.operationId),static_cast<unsigned long>(view.moveOperationId),view.address,
        boolean(view.pending || view.ok),boolean(view.pending),view.pending ? "active" : view.ok ? "succeeded" : "failed",
        static_cast<unsigned>(view.phase),motorOutcome(view.outcome),executionName(view.execution),
        view.completion == Core::ActionCompletion::OBSERVED ? "observed" : "not_observed",boolean(view.runningObserved),
        boolean(view.uncertain),boolean(view.interruptedByStop),boolean(noMotionSent),boolean(view.alreadyAtTarget),boolean(move && move->observationKnown),
        move ? move->rawAlarm : 0,Core::errToString(view.status.code),static_cast<long>(view.status.detail));
    // Error messages are application-owned text; escape them even in diagnostics.
    const char* message = view.error ? view.error : "";
    if (!std::strcmp(message,"none")) message = "";
    for (std::size_t i=0; fits && message[i] && i<256; ++i) {
        const unsigned char ch = static_cast<unsigned char>(message[i]);
        fits = ch < 32 ? append(output_,sizeof(output_),used,"\\u%04x",ch) :
            append(output_,sizeof(output_),used,ch == '"' || ch == '\\' ? "\\%c" : "%c",ch);
    }
    fits = fits && append(output_,sizeof(output_),used,"\",\"read_operation_id\":%lu}",
        static_cast<unsigned long>(view.readOperationId));
    if (fits && view.settingsOnly) {
        --used;
        // Wired bench 16: the active ceiling (the named install or the defaults) and its source.
        PositionLimitsView limits;
        if (host_.positionLimits) host_.positionLimits(host_.context, nullptr, limits);
        const uint16_t subdivision = view.configKnown ? view.subdivision : 0;
        fits = append(output_,sizeof(output_),used,",\"maximum_position_rpm\":%u,\"default_maximum_position_rpm\":%u,\"position_limits\":{\"source\":\"%s\",\"case\":\"%s\",\"max_rpm\":%u,\"max_rate\":%lu,\"min_ramp\":%u}}",
            Core::ESS_RS::positionSpeedLimit(subdivision, limits.limits), Core::ESS_RS::positionSpeedLimit(subdivision),
            positionLimitsSourceName(limits.source), limits.caseName, limits.limits.maximumRpm,
            static_cast<unsigned long>(limits.limits.maximumCommandRate), limits.limits.minimumRampTime);
    }
    if (fits && !view.settingsOnly && !view.subdivisionOnly) {
        --used;
        fits = append(output_, sizeof(output_), used, ",\"position_confirmed\":%s,\"position_mismatch\":%s}",
            boolean(move && move->positionConfirmed), boolean(move && move->positionMismatch));
    }
    if (fits && !view.settingsOnly && view.targetPrepared) {
        --used;
        fits = append(output_,sizeof(output_),used,",\"effective_native\":%lld,\"rounding_error\":%.17g}",
            static_cast<long long>(view.effectiveNative),view.roundingError);
    }
    if (fits && view.settingsOnly && view.profileEvidence) {
        const auto& evidence = *view.profileEvidence;
        char tx[sizeof(evidence.tx) * 2 + 1], rx[sizeof(evidence.rx) * 2 + 1];
        hex(evidence.tx,evidence.txLength,tx,sizeof(tx));
        hex(evidence.rx,evidence.rxLength,rx,sizeof(rx));
        --used; // Extend the complete wrapper; wire evidence stays in JSON diagnostics.
        fits = append(output_,sizeof(output_),used,
            ",\"profile_evidence\":{\"address\":%u,\"configuration_generation\":%lu,\"serial_generation\":%lu,\"pending\":%s,\"ok\":%s,\"tx_hex\":\"%s\",\"rx_hex\":\"%s\",\"tx_accepted\":%llu,\"tx_complete\":%s,\"closure_qualified\":%s,\"closure_earliest_us\":%llu,\"closure_latest_us\":%llu,\"deadline_us\":%llu,\"delivered_us\":%llu,\"error\":\"%s\"}}",
            evidence.address,static_cast<unsigned long>(evidence.generation),static_cast<unsigned long>(evidence.serialGeneration),
            boolean(evidence.pending),boolean(evidence.ok),tx,rx,static_cast<unsigned long long>(evidence.txAccepted),
            boolean(evidence.txComplete),boolean(evidence.closureQualified),
            static_cast<unsigned long long>(evidence.closureEarliestUs),static_cast<unsigned long long>(evidence.closureLatestUs),
            static_cast<unsigned long long>(evidence.deadlineUs),static_cast<unsigned long long>(evidence.deliveredUs),evidence.error);
    }
    if (!fits) return false;
    emit(inspection || view.pending ? 0 : view.operationId);
    return true;
}
bool Console::reportSimpleMotion(uint32_t id, uint32_t operationId, const SimpleMotionView& view) noexcept {
    if (outputPending() || view.pending || view.operationId != operationId) return false;
    return reportSlot(id, operationId, [&] { return formatSimpleMotion(id, view, false); });
}
bool Console::reportMove(uint32_t id, uint32_t operationId, const Ess::MoveContext& context,
                         bool interruptedByStop, const HostTuple* tuple, uint32_t serialGeneration,
                         const MoveRelation& relation) noexcept {
    setReportSerial(tuple, serialGeneration);
    if (outputPending() || context.operationId != operationId ||
        (context.state != Core::ActionState::SUCCEEDED && context.state != Core::ActionState::FAILED)) return false;
    return reportSlot(id, operationId, [&] { return formatMove(id, id, operationId, context, false, interruptedByStop, relation); });
}

bool Console::formatMove(uint32_t id, uint32_t commandId, uint32_t operationId,
                         const Ess::MoveContext& c, bool inspection, bool interruptedByStop, const MoveRelation& relation) noexcept {
    if (c.interruption == Ess::PositionInterruption::INTERRUPT_CURRENT)
        return formatPositionInterrupt(id, commandId, operationId, c, inspection, interruptedByStop, relation);
    std::size_t used = 0;
    const bool ok = c.state == Core::ActionState::SUCCEEDED && c.completion == Core::ActionCompletion::OBSERVED;
    const auto& p = c.prepared;
    const auto& r = c.request.position;
    char alarm[8] = "null", motion[8] = "null";
    if (c.observationKnown) {
        std::snprintf(alarm, sizeof(alarm), "%u", c.rawAlarm);
        std::snprintf(motion, sizeof(motion), "%u", c.rawMotion);
    }
    char radians[32] = "null", approximateNative[32] = "null", approximationLimit[32] = "null";
    if (r.unit == Core::PositionUnit::RADIANS && !r.rationalRadians)
        std::snprintf(radians, sizeof(radians), "%.17g", r.radians);
    if (r.unit == Core::PositionUnit::RADIANS && r.approximate)
        std::snprintf(approximationLimit, sizeof(approximationLimit), "%.17g", r.maximumApproximationError);
    if (!p.exactArithmetic) {
        std::snprintf(approximateNative, sizeof(approximateNative), "%.17g", p.approximateRequestedNative);
    }
    bool fits = append(output_, sizeof(output_), used,
        "{\"type\":\"%s\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"command_id\":%lu,\"operation_id\":%lu,\"move_kind\":\"%s\",\"read_kind\":null,\"action_kind\":null,\"capture_read\":false,\"recovery\":false,\"ok\":%s,\"state\":\"%s\",\"outcome\":\"%s\",\"status\":\"%s\",\"detail\":%ld,\"setup_execution\":\"%s\",\"execution\":\"%s\",\"completion\":\"%s\",\"target\":%lu,\"address\":%u,\"generation\":%lu,\"configuration_generation\":%lu,\"started_us\":%llu,\"deadline_us\":%llu,\"serviced_us\":%llu,\"polls\":%u,\"staging_applied\":%s,\"uncertain\":%s,\"running_observed\":%s,\"observation_known\":%s,\"raw_alarm\":%s,\"raw_motion\":%s,\"native_rpm\":%u,\"ramp\":\"configured\",\"staging_words\":[%u,%u,%u,%u,%u],\"requested\":{\"numerator\":%lld,\"denominator\":%llu,\"unit\":\"%s\",\"frame\":%u,\"relative\":%s,\"wrapped\":%s,\"angle_path\":%u,\"half_turn_tie\":%u,\"basis\":%u,\"rounding\":%u,\"approximate\":%s,\"rational_radians\":%s,\"radians\":%s,\"maximum_quantization_error\":%.17g,\"maximum_approximation_error\":%s},\"effective_native\":%lld,\"endpoint_known\":%s,\"endpoint_native\":%lld,\"displacement_known\":%s,\"displacement_native\":%lld,\"zero_displacement\":%s,\"rounding_error\":%.17g,\"approximation_error_bound\":%.17g,\"exact_arithmetic\":%s,\"requested_native_approximate\":%s,\"staging_evidence\":",
        inspection ? "reply" : "move", static_cast<unsigned long>(id), inspection ? "result" : moveCommand(r),
        static_cast<unsigned long>(commandId), static_cast<unsigned long>(operationId), moveKind(r), boolean(ok),
        c.state == Core::ActionState::SUCCEEDED ? "succeeded" : "failed", motorOutcome(c.outcome), Core::errToString(c.status.code), static_cast<long>(c.status.detail),
        executionName(c.setupExecution), executionName(c.execution), c.completion == Core::ActionCompletion::OBSERVED ? "observed" : "not_observed",
        static_cast<unsigned long>(c.target.id), c.target.address, static_cast<unsigned long>(c.target.generation), static_cast<unsigned long>(p.configurationGeneration),
        static_cast<unsigned long long>(c.startedUs), static_cast<unsigned long long>(c.deadlineUs), static_cast<unsigned long long>(c.servicedUs), c.polls,
        boolean(c.stagingApplied), boolean(c.uncertain), boolean(c.runningObserved), boolean(c.observationKnown), alarm, motion,
        c.request.speedRpm, c.words[0], c.words[1], c.words[2], c.words[3], c.words[4],
        static_cast<long long>(r.value.numerator), static_cast<unsigned long long>(r.value.denominator), unitName(r.unit),
        static_cast<unsigned>(r.frame), boolean(r.relative), boolean(r.wrapped), static_cast<unsigned>(r.path), static_cast<unsigned>(r.tie), static_cast<unsigned>(r.basis), static_cast<unsigned>(r.rounding), boolean(r.approximate), boolean(r.rationalRadians), radians, r.maximumQuantizationError, approximationLimit,
        static_cast<long long>(p.effectiveNative), boolean(p.endpointKnown), static_cast<long long>(p.endpointNative),
        boolean(p.displacementKnown), static_cast<long long>(p.displacementNative), boolean(p.zeroDisplacement), p.roundingError, p.approximationErrorBound, boolean(p.exactArithmetic), approximateNative) &&
        actionEvidence(output_, sizeof(output_), used, c.stagingEvidence) && append(output_, sizeof(output_), used,
        ",\"setup\":\"%s\",\"trigger_step\":%u,\"setup_offset\":%u,\"setup_count\":%u,\"verification_known\":%s,\"verification_words\":[%u,%u,%u,%u,%u],\"verification_raw_hex\":\"",
        c.request.setup == Core::MoveSetup::VERIFY_AND_UPDATE ? "verify" : c.request.setup == Core::MoveSetup::USE_STORED ? "stored" : "write",
        c.triggerStep, c.setupOffset, c.setupCount, boolean(c.verificationKnown),
        c.verificationWords[0], c.verificationWords[1], c.verificationWords[2], c.verificationWords[3], c.verificationWords[4]);
    char verificationRaw[31]; hex(c.verificationRaw, c.verificationLength, verificationRaw, sizeof(verificationRaw));
    fits = fits && append(output_, sizeof(output_), used, "%s\",\"verification_evidence\":", verificationRaw) &&
        actionEvidence(output_, sizeof(output_), used, c.verificationEvidence) && append(output_, sizeof(output_), used, ",\"trigger_evidence\":") &&
        actionEvidence(output_, sizeof(output_), used, c.triggerEvidence) && append(output_, sizeof(output_), used, ",\"activity_evidence\":") &&
        actionEvidence(output_, sizeof(output_), used, c.activityEvidence) && append(output_, sizeof(output_), used, ",\"last_observation\":") &&
        actionEvidence(output_, sizeof(output_), used, c.lastObservation) && append(output_, sizeof(output_), used, ",\"failure_evidence\":") &&
        actionEvidence(output_, sizeof(output_), used, c.failureEvidence) && append(output_, sizeof(output_), used,
        ",\"prerequisites\":{\"target\":%lu,\"generation\":%lu,\"configuration_generation\":%lu,\"observed_us\":%llu,\"maximum_age_us\":%llu,\"raw_alarm\":%u,\"raw_motion\":%u,\"command_units_verified\":%s,\"relative_basis_verified\":%s,\"negative_encoding_verified\":%s,\"configured_ramp_verified\":%s,\"serial_inputs_permit\":%s,\"readiness_qualified\":%s,\"word_order_known\":%s,\"word_order\":%u,\"start_speed_known\":%s,\"start_speed\":%u},\"interrupted_by_stop\":%s",
        static_cast<unsigned long>(c.prerequisites.target.id), static_cast<unsigned long>(c.prerequisites.target.generation),
        static_cast<unsigned long>(c.prerequisites.configurationGeneration), static_cast<unsigned long long>(c.prerequisites.observedUs),
        static_cast<unsigned long long>(c.prerequisites.maximumAgeUs), c.prerequisites.rawAlarm, c.prerequisites.rawMotion,
        boolean(c.prerequisites.commandUnitsVerified), boolean(c.prerequisites.relativeBasisVerified), boolean(c.prerequisites.negativeTwosComplementVerified),
        boolean(c.prerequisites.configuredRampVerified), boolean(c.prerequisites.serialInputsPermit), boolean(c.prerequisites.readinessQualified),
        boolean(c.prerequisites.wordOrderKnown), static_cast<unsigned>(c.prerequisites.wordOrder), boolean(c.prerequisites.startSpeedKnown),
        c.prerequisites.startSpeed, boolean(interruptedByStop)) && append(output_, sizeof(output_), used,
        ",\"reference\":{\"target\":%lu,\"generation\":%lu,\"configuration_generation\":%lu,\"native_known\":%s,\"native_position\":%lld,\"basis\":%u,\"source\":%u,\"observed_us\":%llu,\"maximum_age_us\":%llu}",
        static_cast<unsigned long>(c.reference.target.id), static_cast<unsigned long>(c.reference.target.generation),
        static_cast<unsigned long>(c.reference.configurationGeneration), boolean(c.reference.nativeKnown), static_cast<long long>(c.reference.nativePosition),
        static_cast<unsigned>(c.reference.basis), static_cast<unsigned>(c.reference.source),
        static_cast<unsigned long long>(c.reference.observedUs), static_cast<unsigned long long>(c.reference.maximumAgeUs)) && append(output_, sizeof(output_), used, "}");
    if (fits) {
        --used;
        fits = append(output_, sizeof(output_), used,
            ",\"position_feedback_matches_command\":%s,\"position_confirmed\":%s,\"position_mismatch\":%s,\"observed_position\":%ld,\"observed_speed\":%u,\"position_match_evidence\":",
            boolean(c.prerequisites.positionFeedbackMatchesCommand), boolean(c.positionConfirmed), boolean(c.positionMismatch),
            static_cast<long>(c.observedPosition), c.observedSpeed) &&
            actionEvidence(output_, sizeof(output_), used, c.positionMatchEvidence) && append(output_, sizeof(output_), used, "}");
    }
    if (fits) {
        // Wired bench 07 witnesses: assigned stop/release inputs and what the observation saw.
        --used;
        fits = append(output_, sizeof(output_), used,
            ",\"stop_inputs\":{\"mask\":%u,\"active_low\":%u,\"observed\":%s,\"raw_inputs\":%u,\"stopped_polls\":%u},\"stop_input_evidence\":",
            c.prerequisites.stopInputMask, c.prerequisites.stopInputActiveLow, boolean(c.stopInputObserved), c.rawInputs, c.stoppedPolls) &&
            actionEvidence(output_, sizeof(output_), used, c.stopInputEvidence) &&
            // Wired bench 11 witness: assigned limit inputs (functions 2, 3).
            append(output_, sizeof(output_), used, ",\"limit_inputs\":{\"mask\":%u,\"active_low\":%u,\"observed\":%s},\"limit_input_evidence\":",
                c.prerequisites.limitInputMask, c.prerequisites.limitInputActiveLow, boolean(c.limitInputObserved)) &&
            actionEvidence(output_, sizeof(output_), used, c.limitInputEvidence) && append(output_, sizeof(output_), used, "}");
    }
    if (fits) {
        // Wired bench 16: the position limits the move was admitted with and their install case.
        const char* limitsCase = host_.positionLimitsCase ? host_.positionLimitsCase(host_.context, operationId) : "";
        if (!limitsCase) limitsCase = "";
        --used;
        fits = append(output_, sizeof(output_), used,
            ",\"position_limits\":{\"source\":\"%s\",\"case\":\"%s\",\"max_rpm\":%u,\"max_rate\":%lu,\"min_ramp\":%u}}",
            *limitsCase ? "installed" : "default", limitsCase, c.prerequisites.limits.maximumRpm,
            static_cast<unsigned long>(c.prerequisites.limits.maximumCommandRate), c.prerequisites.limits.minimumRampTime);
    }
    if (fits && relation.originalOperationId) {
        --used;
        fits = moveRelation(output_, sizeof(output_), used, relation) && append(output_, sizeof(output_), used, "}");
    }
    if (!fits || !appendReportSerial(used)) return false;
    emit(inspection ? 0 : operationId);
    return true;
}

bool Console::formatPositionInterrupt(uint32_t id, uint32_t commandId, uint32_t operationId,
        const Ess::MoveContext& c, bool inspection, bool interruptedByStop, const MoveRelation& relation) noexcept {
    std::size_t used = 0;
    const auto& stored = c.stored;
    bool fits = append(output_, sizeof(output_), used,
        "{\"type\":\"%s\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"command_id\":%lu,\"operation_id\":%lu,"
        "\"move_kind\":\"%s\",\"position_interrupt\":true,\"read_kind\":null,\"action_kind\":null,\"capture_read\":false,\"recovery\":false,"
        "\"ok\":false,\"state\":\"%s\",\"outcome\":\"%s\",\"status\":\"%s\",\"detail\":%ld,\"setup_execution\":\"%s\","
        "\"execution\":\"%s\",\"completion\":\"not_observed\",\"target\":%lu,\"address\":%u,\"generation\":%lu,\"configuration_generation\":%lu,"
        "\"started_us\":%llu,\"deadline_us\":%llu,\"serviced_us\":%llu,\"setup\":\"stored\",\"staging_applied\":false,\"uncertain\":%s,"
        "\"observation_known\":false,\"running_observed\":false,\"endpoint_known\":false,\"displacement_known\":false,"
        "\"native_rpm\":%u,\"staging_words\":[%u,%u,%u,%u,%u],\"trigger_step\":%u,\"interrupted_by_stop\":%s,"
        "\"stored\":{\"original_operation_id\":%lu,\"configuration_generation\":%lu,\"target\":%lu,\"address\":%u,\"generation\":%lu,"
        "\"subdivision\":%u,\"word_order\":%u,\"relative\":%s,\"qualified\":%s,\"qualified_us\":%llu,\"maximum_age_us\":%llu,"
        "\"start_speed\":%u,\"acceleration_time\":%u,\"deceleration_time\":%u,\"speed\":%u,\"target_bits\":%lu}",
        inspection ? "reply" : "move", static_cast<unsigned long>(id), inspection ? "result" : "position-interrupt",
        static_cast<unsigned long>(commandId), static_cast<unsigned long>(operationId), stored.relative ? "relative" : "absolute",
        c.state == Core::ActionState::SUCCEEDED ? "succeeded" : "failed", motorOutcome(c.outcome), Core::errToString(c.status.code),
        static_cast<long>(c.status.detail), executionName(c.setupExecution), executionName(c.execution),
        static_cast<unsigned long>(c.target.id), c.target.address, static_cast<unsigned long>(c.target.generation),
        static_cast<unsigned long>(stored.configurationGeneration), static_cast<unsigned long long>(c.startedUs),
        static_cast<unsigned long long>(c.deadlineUs), static_cast<unsigned long long>(c.servicedUs), boolean(c.uncertain),
        stored.profile.speed, c.words[0], c.words[1], c.words[2], c.words[3], c.words[4], c.triggerStep, boolean(interruptedByStop),
        static_cast<unsigned long>(stored.originalOperationId), static_cast<unsigned long>(stored.configurationGeneration),
        static_cast<unsigned long>(stored.target.id), stored.target.address, static_cast<unsigned long>(stored.target.generation),
        stored.subdivision, static_cast<unsigned>(stored.wordOrder), boolean(stored.relative), boolean(stored.qualified),
        static_cast<unsigned long long>(stored.qualifiedUs), static_cast<unsigned long long>(stored.maximumAgeUs),
        stored.profile.startSpeed, stored.profile.accelerationTime, stored.profile.decelerationTime, stored.profile.speed,
        static_cast<unsigned long>(stored.profile.targetBits)) && moveRelation(output_, sizeof(output_), used, relation) &&
        append(output_, sizeof(output_), used, ",\"trigger_evidence\":") && actionEvidence(output_, sizeof(output_), used, c.triggerEvidence) &&
        append(output_, sizeof(output_), used, ",\"failure_evidence\":") && actionEvidence(output_, sizeof(output_), used, c.failureEvidence) &&
        append(output_, sizeof(output_), used, "}");
    if (!fits || !appendReportSerial(used)) return false;
    emit(inspection ? 0 : operationId); return true;
}

bool Console::reportVelocity(uint32_t id, uint32_t operationId, const Ess::VelocityContext& context,
                             bool interruptedByStop, const HostTuple* tuple, uint32_t serialGeneration) noexcept {
    setReportSerial(tuple, serialGeneration);
    if (outputPending() || context.operationId != operationId ||
        (context.state != Core::ActionState::SUCCEEDED && context.state != Core::ActionState::FAILED)) return false;
    for (auto& item : outstanding_) if (item.commandId == id && item.operationId == operationId && !item.transferred) {
        outputFormat_ = item.format;
        syntax_=helpCommand_=nullptr;
        ResultView view;
        if (host_.result) host_.result(host_.context, operationId, view);
        if (!formatVelocity(id, id, operationId, context, false, interruptedByStop, &view)) return false;
        if (item.operationId == operationId) item.transferred = true;
        return true;
    }
    return false;
}

bool Console::formatVelocity(uint32_t id, uint32_t commandId, uint32_t operationId,
                             const Ess::VelocityContext& c, bool inspection, bool interruptedByStop, const ResultView* view) noexcept {
    std::size_t used = 0;
    const auto& r = c.request; const auto& p = c.prepared;
    const bool ok = c.state == Core::ActionState::SUCCEEDED && c.completion == Core::ActionCompletion::OBSERVED;
    char alarm[8] = "null", motion[8] = "null";
    if (c.observationKnown) { std::snprintf(alarm, sizeof(alarm), "%u", c.rawAlarm); std::snprintf(motion, sizeof(motion), "%u", c.rawMotion); }
    char observedRaw[Ess::ACTION_MAX_REPLY_BYTES * 2 + 1];
    hex(c.lastObservation.raw, c.lastObservation.length, observedRaw, sizeof(observedRaw));
    const bool fits = append(output_, sizeof(output_), used,
        "{\"type\":\"%s\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"command_id\":%lu,\"operation_id\":%lu,\"velocity\":true,\"ok\":%s,\"state\":\"%s\",\"outcome\":\"%s\",\"status\":\"%s\",\"detail\":%ld,\"setup_execution\":\"%s\",\"execution\":\"%s\",\"completion\":\"%s\",\"target\":%lu,\"address\":%u,\"generation\":%lu,\"configuration_generation\":%lu,\"started_us\":%llu,\"deadline_us\":%llu,\"stop_due_us\":%llu,\"write_deadline_us\":%llu,\"serviced_us\":%llu,\"polls\":%u,\"phase\":%u,\"staging_applied\":%s,\"uncertain\":%s,\"needs_stop\":%s,\"running_observed\":%s,\"service_missed\":%s,\"observation_known\":%s,\"raw_alarm\":%s,\"raw_motion\":%s,\"native_rpm\":%d,\"ramp\":\"%s\",\"staging_words\":[%u,%u,%u],\"requested_ramp_ms\":[%.17g,%.17g],\"stop_policy\":\"%s\",\"requested\":{\"numerator\":%lld,\"denominator\":%llu,\"position_unit\":%u,\"time_unit\":%u,\"frame\":%u,\"duration_us\":%lu,\"rounding\":%u,\"approximate\":%s,\"maximum_quantization_error_rpm\":%.17g,\"maximum_approximation_error_rpm\":%.17g,\"acceleration\":%.17g,\"deceleration\":%.17g,\"acceleration_unit\":[%u,%u,%u],\"deceleration_unit\":[%u,%u,%u],\"ramp_rounding\":%u},\"rounding_error\":%.17g,\"approximation_error_bound\":%.17g,\"exact_arithmetic\":%s,\"requested_rpm_approximate\":%.17g,\"stop_execution\":\"%s\",\"stop_completion\":\"%s\",\"stop_outcome\":\"%s\",\"interrupted_by_stop\":%s,\"staging_evidence\":",
        inspection ? "reply" : "velocity", static_cast<unsigned long>(id), inspection ? "result" : "velocity",
        static_cast<unsigned long>(commandId), static_cast<unsigned long>(operationId), boolean(ok), ok ? "succeeded" : "failed",
        motorOutcome(c.outcome), Core::errToString(c.status.code), static_cast<long>(c.status.detail), executionName(c.setupExecution), executionName(c.execution),
        c.completion == Core::ActionCompletion::OBSERVED ? "observed" : "not_observed", static_cast<unsigned long>(c.target.id), c.target.address,
        static_cast<unsigned long>(c.target.generation), static_cast<unsigned long>(r.configurationGeneration),
        static_cast<unsigned long long>(c.startedUs), static_cast<unsigned long long>(c.deadlineUs), static_cast<unsigned long long>(c.stopDueUs),
        static_cast<unsigned long long>(std::min(c.stopDueUs, Core::evidenceAgeDeadline(c.prerequisites.observedUs, c.prerequisites.maximumAgeUs))),
        static_cast<unsigned long long>(c.servicedUs),
        c.polls, static_cast<unsigned>(c.phase), boolean(c.stagingApplied), boolean(c.uncertain), boolean(c.needsStop), boolean(c.runningObserved), boolean(c.serviceMissed),
        boolean(c.observationKnown), alarm, motion, p.nativeRpm,
        r.ramp == Core::VelocityRamp::ACCELERATION ? "acceleration" : "configured", c.words[0], c.words[1], c.words[2],
        c.requestedRampMs[0], c.requestedRampMs[1],
        r.stop.behavior == Core::StopBehavior::DIRECT ? "fast" : "normal", static_cast<long long>(r.value.numerator), static_cast<unsigned long long>(r.value.denominator),
        static_cast<unsigned>(r.unit.position), static_cast<unsigned>(r.unit.time), static_cast<unsigned>(r.frame), static_cast<unsigned long>(r.durationUs),
        static_cast<unsigned>(r.rounding), boolean(r.approximate), r.maximumQuantizationErrorRpm, r.maximumApproximationErrorRpm,
        r.acceleration, r.deceleration, static_cast<unsigned>(r.accelerationUnit.position), static_cast<unsigned>(r.accelerationUnit.velocityTime),
        static_cast<unsigned>(r.accelerationUnit.accelerationTime), static_cast<unsigned>(r.decelerationUnit.position),
        static_cast<unsigned>(r.decelerationUnit.velocityTime), static_cast<unsigned>(r.decelerationUnit.accelerationTime),
        static_cast<unsigned>(r.rampRounding),
        p.roundingError, p.approximationErrorBound, boolean(p.exactArithmetic), p.approximateRequestedRpm, executionName(c.stop.execution),
        c.stop.completion == Core::ActionCompletion::OBSERVED ? "observed" : "not_observed", motorOutcome(c.stop.outcome), boolean(interruptedByStop)) &&
        actionEvidence(output_, sizeof(output_), used, c.stagingEvidence) && append(output_, sizeof(output_), used, ",\"trigger_evidence\":") &&
        actionEvidence(output_, sizeof(output_), used, c.triggerEvidence) && append(output_, sizeof(output_), used, ",\"activity_evidence\":") &&
        actionEvidence(output_, sizeof(output_), used, c.activityEvidence) && append(output_, sizeof(output_), used, ",\"failure_evidence\":") &&
        actionEvidence(output_, sizeof(output_), used, c.failureEvidence) && append(output_, sizeof(output_), used, ",\"stop_write_evidence\":") &&
        actionEvidence(output_, sizeof(output_), used, c.stop.writeEvidence) && append(output_, sizeof(output_), used, ",\"stop_observation\":") &&
        actionEvidence(output_, sizeof(output_), used, c.stop.lastObservation) && append(output_, sizeof(output_), used, ",\"stop_failure_evidence\":") &&
        actionEvidence(output_, sizeof(output_), used, c.stop.failureEvidence) && append(output_, sizeof(output_), used,
        ",\"last_observation\":{\"step\":%u,\"raw_hex\":\"%s\",\"earliest_us\":%llu,\"latest_us\":%llu,\"delivered_us\":%llu}",
        c.lastObservation.step, observedRaw, static_cast<unsigned long long>(c.lastObservation.earliestUs),
        static_cast<unsigned long long>(c.lastObservation.latestUs), static_cast<unsigned long long>(c.lastObservation.deliveredUs)) &&
        stopRecoveryEvidence(output_, sizeof(output_), used, view) &&
        // Wired bench 07 witnesses before the timed stop.
        append(output_, sizeof(output_), used,
            ",\"stop_inputs\":{\"mask\":%u,\"active_low\":%u,\"observed\":%s,\"stopped_early\":%s,\"raw_inputs\":%u},\"stop_input_evidence\":",
            c.prerequisites.stopInputMask, c.prerequisites.stopInputActiveLow, boolean(c.stopInputObserved),
            boolean(c.stoppedEarly), c.rawInputs) &&
        actionEvidence(output_, sizeof(output_), used, c.stopInputEvidence) && append(output_, sizeof(output_), used, ",\"stopped_evidence\":") &&
        actionEvidence(output_, sizeof(output_), used, c.stoppedEvidence) &&
        // Wired bench 11 witness: assigned limit inputs (functions 2, 3).
        append(output_, sizeof(output_), used, ",\"limit_inputs\":{\"mask\":%u,\"active_low\":%u,\"observed\":%s},\"limit_input_evidence\":",
            c.prerequisites.limitInputMask, c.prerequisites.limitInputActiveLow, boolean(c.limitInputObserved)) &&
        actionEvidence(output_, sizeof(output_), used, c.limitInputEvidence) && append(output_, sizeof(output_), used, "}");
    if (!fits || !appendReportSerial(used)) return false;
    emit(inspection ? 0 : operationId); return true;
}

bool Console::formatRead(uint32_t id, uint32_t commandId, uint32_t operationId,
                         const Ess::ReadContext& context, bool inspection) noexcept {
    std::size_t used = 0;
    if (outputFormat_ == Format::HUMAN && !inspection && context.kind == Ess::ReadKind::STATE) {
        bool fits = append(output_, sizeof(output_), used, "State %s (operation %lu).\n",
            context.state == Core::ReadState::SUCCEEDED ? "checked" : "read failed", static_cast<unsigned long>(operationId));
        if (Ess::getStateBlock(context, 0, stateView_))
            fits = fits && append(output_, sizeof(output_), used, "Motor: %s, %s. Alarm: %u. Unknown motion bits: 0x%X.\n",
                stateView_.running ? "running" : "not running", stateView_.released ? "released" : "enabled",
                stateView_.rawAlarm, stateView_.unknownMotionBits);
        if (Ess::getStateBlock(context, 2, stateView_)) {
            if (stateView_.pairKnown) fits = fits && append(output_, sizeof(output_), used,
                "Position (raw): %lu. ", static_cast<unsigned long>(stateView_.rawPosition));
            else fits = fits && append(output_, sizeof(output_), used, "Position: unavailable (word order unresolved). ");
            fits = fits && append(output_, sizeof(output_), used, "Speed (raw): %u.\n", stateView_.rawSpeed);
        }
        fits = fits && append(output_, sizeof(output_), used, "Status: %s. Details: @1 result %lu.",
            Core::errToString(context.status.code), static_cast<unsigned long>(operationId));
        if (!fits) return false;
        emit(operationId, true); return true;
    }
    const bool identity = context.kind == Ess::ReadKind::IDENTITY;
    const bool decoded = context.state == MotorControlRS::ReadState::SUCCEEDED &&
        (identity ? Ess::getIdentity(context, identityView_).isOk() : context.kind == Ess::ReadKind::CONFIG ? Ess::getConfig(context, configView_).isOk() :
         context.kind == Ess::ReadKind::VELOCITY_PARAMETERS ? Ess::getVelocityParameters(context, velocityParametersView_).isOk() :
         context.kind == Ess::ReadKind::HOMING_PARAMETERS ? Ess::getHomingParameters(context, homingParametersView_).isOk() : true);
    bool fits = append(output_, sizeof(output_), used,
        "{\"type\":\"%s\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"command_id\":%lu,\"operation_id\":%lu,\"read_kind\":\"%s\",\"ok\":%s,\"state\":\"%s\",\"outcome\":\"%s\",\"status\":\"%s\",\"detail\":%ld,\"target\":%lu,\"address\":%u,\"generation\":%lu,\"started_us\":%llu,\"deadline_us\":%llu,\"serviced_us\":%llu,\"completed_steps\":%u,\"active_serial\":{\"known\":%s,\"baud\":%lu,\"data_bits\":%u,\"parity\":%u,\"stop_bits\":%u},\"%s\":",
        inspection ? "reply" : "read", static_cast<unsigned long>(id), inspection ? "result" : readCommandName(context.kind),
        static_cast<unsigned long>(commandId), static_cast<unsigned long>(operationId), readName(context.kind), boolean(decoded),
        readState(context.state), readOutcome(context.outcome), MotorControlRS::errToString(context.status.code), static_cast<long>(context.status.detail),
        static_cast<unsigned long>(context.target.id), context.target.address, static_cast<unsigned long>(context.target.generation),
        static_cast<unsigned long long>(context.startedUs), static_cast<unsigned long long>(context.deadlineUs),
        static_cast<unsigned long long>(context.servicedUs), context.completedSteps, boolean(context.activeSerial.known),
        static_cast<unsigned long>(context.activeSerial.baud), context.activeSerial.dataBits, static_cast<unsigned>(context.activeSerial.parity),
        context.activeSerial.stopBits, context.kind == Ess::ReadKind::STATE ? "state_blocks" : readName(context.kind));
    if (context.kind == Ess::ReadKind::STATE) {
        fits = fits && append(output_, sizeof(output_), used, "[");
        bool first = true;
        for (uint8_t block = 0; block < Ess::STATE_BLOCK_COUNT && fits; ++block) {
            if (!Ess::getStateBlock(context, block, stateView_)) continue;
            fits = append(output_, sizeof(output_), used, "%s", first ? "" : ",") && stateValue(output_, sizeof(output_), used, stateView_);
            first = false;
        }
        fits = fits && append(output_, sizeof(output_), used, "]");
    } else if (!decoded) fits = fits && append(output_, sizeof(output_), used, "null");
    else if (context.kind == Ess::ReadKind::VELOCITY_PARAMETERS) {
        const auto& v = velocityParametersView_;
        fits = fits && append(output_, sizeof(output_), used,
            "{\"raw_speed\":%u,\"raw_acceleration_time\":%u,\"raw_deceleration_time\":%u,\"acceleration_time_in_range\":%s,\"deceleration_time_in_range\":%s,\"speed_signed_resolution\":%u,\"speed_scale_resolution\":%u,\"ramp_scale_resolution\":%u}",
            v.rawSpeed, v.rawAccelerationTime, v.rawDecelerationTime, boolean(v.accelerationTimeInRange),
            boolean(v.decelerationTimeInRange), static_cast<unsigned>(v.speedSignedResolution),
            static_cast<unsigned>(v.speedScaleResolution), static_cast<unsigned>(v.rampScaleResolution));
    }
    else if (context.kind == Ess::ReadKind::HOMING_PARAMETERS) {
        const auto& v = homingParametersView_;
        const char* support = !v.methodKnown ? "unknown" : v.methodSupport == Ess::HomeSupport::IMPLEMENTED ? "implemented" :
            v.methodSupport == Ess::HomeSupport::UNIMPLEMENTED ? "unimplemented" : "unresolved";
        fits = fits && append(output_, sizeof(output_), used,
            "{\"raw_auxiliary\":%u,\"raw_method\":%u,\"raw_search_speed\":%u,\"raw_return_speed\":%u,\"raw_ramp_time\":%u,\"raw_offset_words\":[%u,%u],\"auxiliary_known\":%s,\"method_known\":%s,\"method_support\":\"%s\",\"search_speed_in_range\":%s,\"return_speed_in_range\":%s,\"ramp_time_in_range\":%s,\"speed_scale_resolution\":%u,\"ramp_scale_resolution\":%u,\"offset_word_order_resolution\":%u,\"offset_signed_resolution\":%u,\"offset_scale_resolution\":%u}",
            v.rawAuxiliary, v.rawMethod, v.rawSearchSpeed, v.rawReturnSpeed, v.rawRampTime, v.rawOffsetWords[0], v.rawOffsetWords[1],
            boolean(v.auxiliaryKnown), boolean(v.methodKnown), support, boolean(v.searchSpeedInRange), boolean(v.returnSpeedInRange),
            boolean(v.rampTimeInRange), static_cast<unsigned>(v.speedScaleResolution), static_cast<unsigned>(v.rampScaleResolution),
            static_cast<unsigned>(v.offsetWordOrderResolution), static_cast<unsigned>(v.offsetSignedResolution), static_cast<unsigned>(v.offsetScaleResolution));
    }
    else if (identity) {
        const auto& v = identityView_;
        fits = fits && append(output_, sizeof(output_), used,
            "{\"raw_model\":%u,\"raw_version\":%u,\"raw_active_node\":%u,\"raw_dip\":%u,\"active_node_known\":%s,\"active_node\":%u,\"model_resolution\":%u,\"version_resolution\":%u,\"dip_resolution\":%u,\"dip_issues\":%lu,\"model\":\"mapping_unresolved\",\"firmware\":\"mapping_unresolved\",\"dip\":\"mapping_conflict_unresolved\"}",
            v.rawModel, v.rawVersion, v.rawActiveNode, v.rawDip, boolean(v.activeNodeKnown), v.activeNode,
            static_cast<unsigned>(v.modelResolution), static_cast<unsigned>(v.versionResolution), static_cast<unsigned>(v.dipResolution),
            static_cast<unsigned long>(v.dipIssues));
    } else {
        const auto& v = configView_; const auto& raw = v.raw;
        fits = fits && append(output_, sizeof(output_), used,
            "{\"raw\":{\"direction\":%u,\"subdivision\":%u,\"custom_node\":%u,\"baud\":%u,\"format\":%u,\"over_limit_stop\":%u,\"soft_limit_enable\":%u,\"word_order\":%u,\"input_polarity\":%u,\"algorithm\":%u,\"encoder_resolution\":%u},\"known\":{\"direction\":%s,\"baud\":%s,\"format\":%s,\"over_limit_stop\":%s,\"soft_limit_enable\":%s,\"word_order\":%s,\"algorithm\":%s},\"unknown_polarity_bits\":%u,\"subdivision_resolution\":%u,\"encoder_resolution\":%u,\"subdivision_issues\":%lu,\"custom_node_issues\":%lu,\"over_limit_stop_issues\":%lu,\"soft_limit_issues\":%lu,\"encoder_scale_source\":%u,\"inputs\":[",
            raw.direction, raw.subdivision, raw.customNode, raw.baud, raw.format, raw.overLimitStop, raw.softLimitEnable,
            raw.wordOrder, raw.inputPolarity, raw.algorithm, raw.encoderResolution, boolean(v.directionKnown), boolean(v.baudKnown),
            boolean(v.formatKnown), boolean(v.overLimitStopKnown), boolean(v.softLimitEnableKnown), boolean(v.wordOrderKnown),
            boolean(v.algorithmKnown), v.unknownPolarityBits, static_cast<unsigned>(v.subdivisionResolution), static_cast<unsigned>(v.encoderResolution),
            static_cast<unsigned long>(v.subdivisionIssues), static_cast<unsigned long>(v.customNodeIssues),
            static_cast<unsigned long>(v.overLimitStopIssues), static_cast<unsigned long>(v.softLimitIssues),
            static_cast<unsigned>(v.units.encoder.countsPerUnit.source));
        for (std::size_t i = 0; i < Ess::READ_INPUT_COUNT && fits; ++i)
            fits = append(output_, sizeof(output_), used,
                "%s{\"function\":%u,\"known\":%s,\"inverted\":%s,\"wiring\":%u,\"level_known\":%s,\"level\":null,\"assignment\":\"%s\",\"declared_wiring\":\"%s\"}",
                i ? "," : "", raw.inputFunctions[i], boolean(v.inputFunctionKnown[i]), boolean(v.inputInverted[i]),
                static_cast<unsigned>(v.wiring[i]), boolean(v.inputLevelKnown[i]),
                !v.inputFunctionKnown[i] ? "unresolved" : raw.inputFunctions[i] == 0 ? "disabled" : "assigned",
                v.wiring[i] == Core::InputWiring::CONNECTED ? "connected" : v.wiring[i] == Core::InputWiring::UNCONNECTED ? "unconnected" : "unknown");
        fits = fits && append(output_, sizeof(output_), used,
            "],\"stored_serial\":{\"baud_code\":%u,\"format_code\":%u,\"activation\":\"power_cycle_required\"},\"units\":\"command_scale_unresolved_encoder_readback_only\"}", raw.baud, raw.format);
    }
    if (context.kind == Ess::ReadKind::VELOCITY_PARAMETERS || context.kind == Ess::ReadKind::HOMING_PARAMETERS)
        fits = fits && append(output_, sizeof(output_), used, ",\"configuration_generation\":%lu",
            static_cast<unsigned long>(context.configurationGeneration));
    if (context.kind == Ess::ReadKind::STATE)
        fits = fits && append(output_, sizeof(output_), used,
            ",\"decode_config\":{\"operation_id\":%lu,\"word_order_known\":%s,\"word_order\":%u,\"algorithm_known\":%s,\"algorithm\":%u}",
            static_cast<unsigned long>(context.configOperationId), boolean(context.stateWordOrderKnown), static_cast<unsigned>(context.stateWordOrder),
            boolean(context.stateAlgorithmKnown), static_cast<unsigned>(context.stateAlgorithm));
    fits = fits && append(output_, sizeof(output_), used, ",\"steps\":[");
    bool firstStep = true;
    for (std::size_t i = 0; i < Ess::READ_MAX_STEPS && fits; ++i) {
        const auto& v = context.observations[i];
        if (!v.count) continue; // Failed evidence does not increment completedSteps.
        uint8_t tx[Ess::READ_REQUEST_LEN]; char txHex[Ess::READ_REQUEST_LEN * 2 + 1], rxHex[Ess::READ_MAX_REPLY_BYTES * 2 + 1];
        const auto txLength = Ess::buildReadRegisters(context.target.address, v.first, v.count, tx, sizeof(tx));
        hex(tx, txLength, txHex, sizeof(txHex)); hex(v.raw, v.length, rxHex, sizeof(rxHex));
        fits = append(output_, sizeof(output_), used,
            "%s{\"step\":%u,\"first\":%u,\"count\":%u,\"event\":%u,\"status\":\"%s\",\"detail\":%ld,\"frame_error\":%u,\"qualified\":%s,\"attempted_us\":%llu,\"earliest_us\":%llu,\"latest_us\":%llu,\"delivered_us\":%llu,\"tx\":\"%s\",\"rx\":\"%s\",\"received_length\":%u,\"tx_accepted\":%u,\"execution_unknown\":%s,\"transport_detail\":%ld}",
            firstStep ? "" : ",", static_cast<unsigned>(i), v.first, v.count, static_cast<unsigned>(v.event),
            MotorControlRS::errToString(v.status.code), static_cast<long>(v.status.detail), static_cast<unsigned>(v.frameError), boolean(v.qualified),
            static_cast<unsigned long long>(v.attemptedUs), static_cast<unsigned long long>(v.earliestUs), static_cast<unsigned long long>(v.latestUs), static_cast<unsigned long long>(v.deliveredUs),
            txHex, rxHex, static_cast<unsigned>(v.receivedLength), static_cast<unsigned>(v.txAccepted), boolean(v.executionUnknown), static_cast<long>(v.transportDetail));
        firstStep = false;
    }
    fits = fits && append(output_, sizeof(output_), used, "]}");
    if (!fits) {
        error(id, inspection ? "result" : readCommandName(context.kind), "output_full");
        if (!inspection) { if (outputPending_) pendingTerminalOperation_ = operationId; else untrack(operationId); }
        return true;
    }
    if (!appendReportSerial(used)) return false;
    emit(inspection ? 0 : operationId); return true;
}

bool Console::formatRecovery(uint32_t id, uint32_t commandId, uint32_t operationId,
                             const Rtu::RecoveryResult& result, bool inspection) noexcept {
    const char* outcome = recoveryOutcomeName(result.outcome);
    const int written = std::snprintf(output_, sizeof(output_),
        "{\"type\":\"%s\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"command_id\":%lu,\"operation_id\":%lu,\"ok\":%s,\"recovery\":true,\"outcome\":\"%s\",\"transport\":\"%s\",\"requested_us\":%llu,\"deadline_us\":%llu,\"finished_us\":%llu}",
        inspection ? "reply" : "recovery", static_cast<unsigned long>(id), inspection ? "result" : "recover",
        static_cast<unsigned long>(commandId), static_cast<unsigned long>(operationId),
        boolean(result.outcome == Rtu::RecoveryOutcome::RECOVERED), outcome, Rtu::reasonName(result.reason),
        static_cast<unsigned long long>(result.requestedUs), static_cast<unsigned long long>(result.deadlineUs),
        static_cast<unsigned long long>(result.finishedUs));
    if (written < 0 || static_cast<std::size_t>(written) >= sizeof(output_)) {
        error(id, inspection ? "result" : "recover", "output_full");
        if (!inspection) { if (outputPending_) pendingTerminalOperation_ = operationId; else untrack(operationId); }
        return true;
    }
    std::size_t used = static_cast<std::size_t>(written);
    if (!appendReportSerial(used)) return false;
    emit(inspection ? 0 : operationId);
    return true;
}


bool groupIntent(char* output, std::size_t capacity, std::size_t& used, const Core::MoveRequest& move) {
    const auto& p = move.position;
    return append(output, capacity, used,
        "{\"relative\":%s,\"wrapped\":%s,\"value\":[%lld,%llu],\"unit\":\"%s\",\"frame\":%u,\"configuration_generation\":%lu,\"basis\":%u,\"path\":%u,\"tie\":%u,\"rounding\":%u,\"maximum_quantization_error\":%.17g,\"approximate\":%s,\"rational_radians\":%s,\"radians\":%.17g,\"maximum_approximation_error\":%.17g,\"speed_rpm\":%u,\"ramp\":%u,\"setup\":\"%s\"}",
        boolean(p.relative), boolean(p.wrapped), static_cast<long long>(p.value.numerator),
        static_cast<unsigned long long>(p.value.denominator), unitName(p.unit), static_cast<unsigned>(p.frame),
        static_cast<unsigned long>(p.configurationGeneration), static_cast<unsigned>(p.basis), static_cast<unsigned>(p.path),
        static_cast<unsigned>(p.tie), static_cast<unsigned>(p.rounding), p.maximumQuantizationError,
        boolean(p.approximate), boolean(p.rationalRadians), p.radians, p.maximumApproximationError,
        move.speedRpm, static_cast<unsigned>(move.ramp), move.setup == Core::MoveSetup::WRITE_ALL ? "write" :
        move.setup == Core::MoveSetup::VERIFY_AND_UPDATE ? "verify" : "stored");
}
bool groupPolicy(const char* const* tokens, std::size_t count, GroupMoveRequest& request) {
    std::size_t next = 0;
    if (count >= 2 && !std::strcmp(tokens[0], "start")) {
        if (!std::strcmp(tokens[1], "staged")) request.start = GroupStartMode::STAGED;
        else if (!std::strcmp(tokens[1], "sequential")) request.start = GroupStartMode::SEQUENTIAL;
        else return false;
        next = 2;
    }
    if (next >= count || std::strcmp(tokens[next++], "on-failure")) return false;
    if (next + 1 == count && !std::strcmp(tokens[next], "leave")) request.onFailure = GroupFailurePolicy::LEAVE;
    else if (next + 2 == count && !std::strcmp(tokens[next], "stop") && !std::strcmp(tokens[next + 1], "normal")) request.onFailure = GroupFailurePolicy::STOP_NORMAL;
    else if (next + 2 == count && !std::strcmp(tokens[next], "stop") && !std::strcmp(tokens[next + 1], "fast")) request.onFailure = GroupFailurePolicy::STOP_FAST;
    else return false;
    return true;
}
// A drive address token of a group route, 1..247.
bool groupAddress(const char* token, uint32_t& address) {
    return number(token, address) && address >= 1 && address <= 247;
}
// The move words `<value> <unit> <frame> <rpm> configured` of `group move` and `group plan add`.
bool groupMoveWords(const char* const* tokens, Core::MoveRequest& move) {
    Core::Rational speed;
    if (!Core::parseExactNumber(tokens[0], move.position.value) || !positionUnit(tokens[1], move.position.unit) ||
        !coordinateFrame(tokens[2], move.position.frame) || !Core::parseExactNumber(tokens[3], speed) ||
        speed.denominator != 1 || speed.numerator <= 0 || speed.numerator > UINT16_MAX ||
        std::strcmp(tokens[4], "configured")) return false;
    move.speedRpm = static_cast<uint16_t>(speed.numerator);
    move.ramp = Core::MoveRamp::VERIFIED_CONFIGURED;
    return true;
}

// One `group` route. Each member keeps its own child operation, reservation and
// evidence; the terminal group line copies every member's outcome. A group stop
// dispatches under output pressure like `stop`, from its own two slots.
void Console::group(uint32_t id, const char* const* tokens, std::size_t count) noexcept {
    const char* sub = count ? tokens[0] : "";
    const bool stop = std::strcmp(sub, "stop") == 0;
    if (outputPending() && !stop) { ++inputDropped_; return; }
    // Task-context storage: a 15-member request never lands on the loop stack.
    GroupCommand& request = groupRequest_;
    request.~GroupCommand(); new (&request) GroupCommand();
    const char* command = "group";
    bool asynchronous = false;
    if (!std::strcmp(sub, "show") || !std::strcmp(sub, "status") || !std::strcmp(sub, "clear")) {
        request.kind = sub[1] == 'h' ? GroupCommandKind::SHOW : sub[1] == 't' ? GroupCommandKind::STATUS : GroupCommandKind::CLEAR;
        command = request.kind == GroupCommandKind::SHOW ? "group-show" : request.kind == GroupCommandKind::STATUS ? "group-status" : "group-clear";
        if (count != 1) { error(id, command, "invalid_arguments"); return; }
    } else if (!std::strcmp(sub, "set")) {
        command = "group-set"; request.kind = GroupCommandKind::SET; asynchronous = true;
        if (count < 2 || count - 1 > GROUP_CAPACITY) { error(id, command, "invalid_arguments"); return; }
        for (std::size_t i = 1; i < count; ++i) {
            uint32_t address = 0;
            if (!groupAddress(tokens[i], address)) { error(id, command, "invalid_address"); return; }
            for (std::size_t j = 0; j < request.count; ++j)
                if (request.addresses[j] == address) { error(id, command, "duplicate_address"); return; }
            request.addresses[request.count++] = static_cast<uint8_t>(address);
        }
    } else if (!std::strcmp(sub, "wiring")) {
        command = "group-wiring"; request.kind = GroupCommandKind::WIRING;
        uint32_t address = 0;
        if (count != 4 || !groupAddress(tokens[1], address)) { error(id, command, "invalid_arguments"); return; }
        const char* terminal = tokens[2];
        if (std::strlen(terminal) != 2 ||
            !((terminal[0] == 'x' && terminal[1] >= '0' && terminal[1] <= '3') ||
              (terminal[0] == 'y' && terminal[1] >= '0' && terminal[1] <= '1'))) { error(id, command, "invalid_arguments"); return; }
        request.address = static_cast<uint8_t>(address);
        request.terminal = static_cast<uint8_t>(terminal[1] - '0' + (terminal[0] == 'y' ? 4 : 0));
        if (!std::strcmp(tokens[3], "connected")) request.wiring = Core::InputWiring::CONNECTED;
        else if (!std::strcmp(tokens[3], "unconnected")) request.wiring = Core::InputWiring::UNCONNECTED;
        else if (std::strcmp(tokens[3], "unknown")) { error(id, command, "invalid_arguments"); return; }
    } else if (!std::strcmp(sub, "read")) {
        command = "group-read-state"; request.kind = GroupCommandKind::READ_STATE; asynchronous = true;
        if (count != 2 || std::strcmp(tokens[1], "state")) { error(id, command, "invalid_arguments"); return; }
    } else if (stop) {
        command = "group-stop"; request.kind = GroupCommandKind::STOP; asynchronous = true;
        if (count != 2) { error(id, command, "invalid_arguments"); return; }
        if (!std::strcmp(tokens[1], "normal")) request.stop = Core::StopBehavior::CONFIGURED_DECELERATION;
        else if (!std::strcmp(tokens[1], "fast")) request.stop = Core::StopBehavior::DIRECT;
        else { error(id, command, "unsupported_policy"); return; }
    } else if (!std::strcmp(sub, "axis")) {
        command = "group-axis"; request.kind = GroupCommandKind::AXIS;
        uint32_t address = 0;
        if (count < 3 || !groupAddress(tokens[1], address)) { error(id, command, "invalid_arguments"); return; }
        request.address = static_cast<uint8_t>(address);
        const bool prepare = !std::strcmp(tokens[2], "prepare");
        const std::size_t first = prepare ? 3 : 2;
        if (!axisRequest(tokens + first, count - first, prepare, request.axis)) { error(id, command, "invalid_arguments"); return; }
    } else if (!std::strcmp(sub, "start-speed")) {
        const bool install = count > 1 && !std::strcmp(tokens[1], "install");
        command = install ? "group-start-speed-install" : "group-start-speed-inspect";
        uint32_t address = 0;
        if (count != (install ? 9u : 3u) || (!install && std::strcmp(tokens[1], "inspect")) ||
            !groupAddress(tokens[2], address)) { error(id, command, "invalid_arguments"); return; }
        request.address = static_cast<uint8_t>(address);
        request.kind = install ? GroupCommandKind::START_SPEED_RELATION : GroupCommandKind::START_SPEED_INSPECT;
        if (install) {
            auto& supplied = request.startSpeed;
            auto& relation = supplied.relation;
            auto& target = relation.target;
            uint32_t raw = 0, rpm = 0;
            if (!number(tokens[3], supplied.declaration) || !supplied.declaration ||
                !number(tokens[4], target.generation) || !target.generation ||
                !number(tokens[5], relation.configurationGeneration) || !relation.configurationGeneration ||
                !number(tokens[6], supplied.serialGeneration) || !supplied.serialGeneration ||
                !number(tokens[7], raw) || raw > 3000 || !number(tokens[8], rpm) || !rpm || rpm > 3000) {
                error(id, command, "invalid_arguments"); return;
            }
            target.id = address; target.address = request.address;
            relation.rawStartSpeed = static_cast<uint16_t>(raw);
            relation.minimumPositionSpeedRpm = static_cast<uint16_t>(rpm);
            request.qualifyNow = true;
        }
    } else if (!std::strcmp(sub, "reference")) {
        command = "group-reference"; request.kind = GroupCommandKind::REFERENCE;
        uint32_t address = 0;
        if (count < 3 || !groupAddress(tokens[1], address)) { error(id, command, "invalid_arguments"); return; }
        request.address = static_cast<uint8_t>(address);
        if (count == 3 && !std::strcmp(tokens[2], "revoke")) request.kind = GroupCommandKind::REFERENCE_REVOKE;
        else {
            uint32_t fields[7] = {};
            Core::Rational native;
            if (count != 10 || std::strcmp(tokens[9], "command-coordinate-qualified") ||
                !Core::parseExactNumber(tokens[7], native) || native.denominator != 1) { error(id, command, "invalid_arguments"); return; }
            for (std::size_t i = 0; i < 5; ++i)
                if (!number(tokens[i + 2], fields[i]) || !fields[i]) { error(id, command, "invalid_arguments"); return; }
            if (!number(tokens[8], fields[5])) { error(id, command, "invalid_arguments"); return; }
            auto& supplied = request.reference;
            supplied.declaration = fields[0]; supplied.configurationOperationId = fields[3];
            supplied.motionOperationId = supplied.feedbackOperationId = fields[4];
            auto& reference = supplied.reference;
            reference.target.id = address; reference.target.address = static_cast<uint8_t>(address); reference.target.generation = fields[1];
            reference.configurationGeneration = fields[2]; reference.nativePosition = native.numerator;
            reference.nativeKnown = reference.idle = reference.stationary = true;
            reference.source = Core::ScaleSource::QUALIFIED; reference.maximumAgeUs = fields[5];
        }
    } else if (!std::strcmp(sub, "plan")) {
        if (count < 2) { error(id, "group-plan", "invalid_arguments"); return; }
        if (!std::strcmp(tokens[1], "begin")) {
            command = "group-plan-begin"; request.kind = GroupCommandKind::PLAN_BEGIN;
            if (!groupPolicy(tokens + 2, count - 2, request.move)) { error(id, command, "failure_policy_required"); return; }
        } else if (!std::strcmp(tokens[1], "add")) {
            command = "group-plan-add";
            request.kind = GroupCommandKind::PLAN_ADD;
            uint32_t address = 0;
            auto& move = request.move.move;
            if ((count != 9 && count != 11) || !groupAddress(tokens[2], address) ||
                (std::strcmp(tokens[3], "relative") && std::strcmp(tokens[3], "absolute")) || !groupMoveWords(tokens + 4, move)) {
                error(id, command, "invalid_arguments");
                return;
            }
            request.address = static_cast<uint8_t>(address);
            move.position.relative = !std::strcmp(tokens[3], "relative");
            if (count == 11) {
                if (std::strcmp(tokens[9], "setup")) { error(id, command, "invalid_arguments"); return; }
                if (!std::strcmp(tokens[10], "write")) move.setup = Core::MoveSetup::WRITE_ALL;
                else if (!std::strcmp(tokens[10], "verify")) move.setup = Core::MoveSetup::VERIFY_AND_UPDATE;
                else { error(id, command, "invalid_arguments"); return; }
            }
        } else {
            if (count != 2) { error(id, "group-plan", "invalid_arguments"); return; }
            if (!std::strcmp(tokens[1], "show")) { command = "group-plan-show"; request.kind = GroupCommandKind::PLAN_SHOW; }
            else if (!std::strcmp(tokens[1], "clear")) { command = "group-plan-clear"; request.kind = GroupCommandKind::PLAN_CLEAR; }
            else if (!std::strcmp(tokens[1], "submit")) { command = "group-move"; request.kind = GroupCommandKind::PLAN_SUBMIT; asynchronous = true; }
            else { error(id, "group-plan", "invalid_arguments"); return; }
        }
    } else if (!std::strcmp(sub, "move")) {
        command = "group-move"; request.kind = GroupCommandKind::MOVE; asynchronous = true;
        auto& move = request.move.move;
        if (count < 2 || (std::strcmp(tokens[1], "absolute") == 0 || std::strcmp(tokens[1], "angle") == 0)) {
            error(id, command, count < 2 ? "invalid_arguments" : "unsupported"); return;
        }
        if (std::strcmp(tokens[1], "relative") || count < 7) { error(id, command, "invalid_arguments"); return; }
        if (!groupMoveWords(tokens + 2, move)) { error(id, command, "invalid_arguments"); return; }
        move.position.relative = true;
        std::size_t next = 7;
        if (next < count && !std::strcmp(tokens[next], "setup")) {
            if (next + 1 >= count) { error(id, command, "invalid_arguments"); return; }
            if (!std::strcmp(tokens[next + 1], "write")) move.setup = Core::MoveSetup::WRITE_ALL;
            else if (!std::strcmp(tokens[next + 1], "verify")) move.setup = Core::MoveSetup::VERIFY_AND_UPDATE;
            else { error(id, command, "invalid_arguments"); return; }
            next += 2;
        }
        if (next < count && !std::strcmp(tokens[next], "start")) {
            if (next + 1 >= count) { error(id, command, "invalid_arguments"); return; }
            if (!std::strcmp(tokens[next + 1], "staged")) request.move.start = GroupStartMode::STAGED;
            else if (!std::strcmp(tokens[next + 1], "sequential")) request.move.start = GroupStartMode::SEQUENTIAL;
            else { error(id, command, "invalid_arguments"); return; }
            next += 2;
        }
        // Staging always writes all five words; verify-first belongs to sequential starts.
        if (request.move.start == GroupStartMode::STAGED && move.setup == Core::MoveSetup::VERIFY_AND_UPDATE) {
            error(id, command, "invalid_arguments"); return;
        }
        // The failure policy is mandatory; there is no default.
        if (next >= count || std::strcmp(tokens[next], "on-failure")) { error(id, command, "failure_policy_required"); return; }
        ++next;
        if (next + 1 == count && !std::strcmp(tokens[next], "leave")) request.move.onFailure = GroupFailurePolicy::LEAVE;
        else if (next + 2 == count && !std::strcmp(tokens[next], "stop") && !std::strcmp(tokens[next + 1], "normal"))
            request.move.onFailure = GroupFailurePolicy::STOP_NORMAL;
        else if (next + 2 == count && !std::strcmp(tokens[next], "stop") && !std::strcmp(tokens[next + 1], "fast"))
            request.move.onFailure = GroupFailurePolicy::STOP_FAST;
        else { error(id, command, "failure_policy_required"); return; }
    } else { error(id, "group", "invalid_arguments"); return; }
    if (!host_.group) { error(id, command, "unavailable"); return; }
    GroupReply& reply = groupReply_;
    reply = GroupReply();
    if (!asynchronous) {
        const Action result = host_.group(host_.context, id, request, reply);
        if (request.kind == GroupCommandKind::AXIS && result == Action::OK && reply.axis) {
            std::size_t used = 0;
            if (!append(output_, sizeof(output_), used, "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"group-axis\",\"ok\":true,\"result\":\"done\",\"code\":\"OK\",\"detail\":0", static_cast<unsigned long>(id)) ||
                !axisView(output_, sizeof(output_), used, *reply.axis, request.axis.kind == AxisCommandKind::PREPARE)) error(id, command, "output_full");
            else emit();
            return;
        }
        if (request.kind == GroupCommandKind::START_SPEED_INSPECT || request.kind == GroupCommandKind::START_SPEED_RELATION) {
            if (!formatGroupStartSpeed(id, command, result, request.address, reply)) error(id, command, "output_full");
        } else if (!formatGroupView(id, command, result, reply.view)) error(id, command, "output_full");
        return;
    }
    const bool available = availableSlot(false, stop) != OUTSTANDING_SLOTS;
    if (available) beginWork();
    const Action result = available ? host_.group(host_.context, id, request, reply) : Action::BUSY;
    const uint32_t operationId = result == Action::OK ? reply.operationId : 0;
    if (result == Action::OK) track(id, operationId, false, stop);
    if (stop && outputPending()) {
        retainStopReply(id, command, result, reply.address, operationId);
    } else action(id, command, result, reply.address, operationId);
}

bool Console::formatGroupStartSpeed(uint32_t id, const char* command, Action result, uint8_t address,
                                    const GroupReply& reply) noexcept {
    std::size_t used = 0;
    if (!append(output_, sizeof(output_), used,
        "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"ok\":%s,\"result\":\"%s\",\"bus_traffic\":false,\"address\":%u",
        static_cast<unsigned long>(id), command, boolean(result == Action::OK),
        result == Action::OK ? "done" : actionName(result), address)) return false;
    if (result != Action::OK) {
        if (!append(output_, sizeof(output_), used, ",\"reason\":\"%s\"}", reply.reason ? reply.reason : actionName(result))) return false;
    } else {
        if (!reply.view || reply.view->count > GROUP_CAPACITY) return false;
        const auto& view = *reply.view;
        uint8_t i = 0;
        while (i < view.count && view.members[i].address != address) ++i;
        if (i == view.count) return false;
        const auto& m = view.members[i];
        const auto& c = m.rawConfig;
        if (!append(output_, sizeof(output_), used,
            ",\"target\":%lu,\"declaration\":%lu,\"binding_generation\":%lu,\"configuration_generation\":%lu,\"serial_generation\":%lu,"
            "\"now_us\":%llu,\"maximum_age_us\":%llu,\"current\":%s,\"identity_known\":%s,\"raw_model\":%u,\"raw_version\":%u,"
            "\"raw_active_node\":%u,\"raw_dip\":%u,\"config_known\":%s",
            static_cast<unsigned long>(m.target.id), static_cast<unsigned long>(view.declaration),
            static_cast<unsigned long>(m.target.generation), static_cast<unsigned long>(m.configurationGeneration),
            static_cast<unsigned long>(view.serialGeneration), static_cast<unsigned long long>(view.nowUs),
            static_cast<unsigned long long>(view.maximumAgeUs), boolean(m.current), boolean(m.identityKnown),
            m.rawModel, m.rawVersion, m.rawActiveNode, m.rawDip, boolean(m.configKnown)) ||
            !append(output_, sizeof(output_), used,
            ",\"config\":{\"direction\":%u,\"subdivision\":%u,\"custom_node\":%u,\"baud\":%u,\"format\":%u,"
            "\"over_limit_stop\":%u,\"soft_limit_enable\":%u,\"word_order\":%u,\"input_polarity\":%u,"
            "\"algorithm\":%u,\"encoder_resolution\":%u},\"input_functions\":[%u,%u,%u,%u]",
            c.direction, c.subdivision, c.customNode, c.baud, c.format, c.overLimitStop, c.softLimitEnable,
            c.wordOrder, c.inputPolarity, c.algorithm, c.encoderResolution,
            c.inputFunctions[0], c.inputFunctions[1], c.inputFunctions[2], c.inputFunctions[3]) ||
            !append(output_, sizeof(output_), used,
            ",\"profile_known\":%s,\"profile_fresh\":%s,\"profile_observed_us\":%llu,\"profile_words\":[%u,%u,%u,%u,%u,%u],"
            "\"raw_word\":%u,\"minimum_rpm\":%u,\"qualified_us\":%llu,\"start_speed_relation_required\":%s,\"start_speed_relation_valid\":%s}",
            boolean(m.profileKnown), boolean(m.profileFresh), static_cast<unsigned long long>(m.profileObservedUs),
            m.profile[0], m.profile[1], m.profile[2], m.profile[3], m.profile[4], m.profile[5],
            m.profile[0], m.minimumPositionSpeedRpm, static_cast<unsigned long long>(m.relationQualifiedUs),
            boolean(m.startSpeedRelationRequired), boolean(m.startSpeedRelationValid))) return false;
    }
    emit();
    return true;
}

bool Console::formatGroupView(uint32_t id, const char* command, Action result, const GroupView* view) noexcept {
    const bool status = std::strcmp(command, "group-status") == 0;
    std::size_t used = 0;
    if (!append(output_, sizeof(output_), used,
        "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"ok\":%s,\"result\":\"%s\",\"bus_traffic\":false",
        static_cast<unsigned long>(id), command, boolean(result == Action::OK), result == Action::OK ? "done" : actionName(result))) return false;
    if (view) {
        if (!append(output_, sizeof(output_), used,
            ",\"capacity\":%u,\"count\":%u,\"declaration\":%lu,\"binding_generation\":%lu,\"sequencing\":%s,\"operations\":{\"set\":%lu,\"read_state\":%lu,\"move\":%lu,\"stops\":[%lu,%lu]},\"members\":[",
            static_cast<unsigned>(GROUP_CAPACITY), static_cast<unsigned>(view->count), static_cast<unsigned long>(view->declaration),
            static_cast<unsigned long>(view->bindingGeneration), boolean(view->sequencing), static_cast<unsigned long>(view->setOperationId),
            static_cast<unsigned long>(view->readOperationId), static_cast<unsigned long>(view->moveOperationId),
            static_cast<unsigned long>(view->stopOperationIds[0]), static_cast<unsigned long>(view->stopOperationIds[1]))) return false;
        for (uint8_t i = 0; i < view->count && i < GROUP_CAPACITY; ++i) {
            const auto& m = view->members[i];
            if (i && !append(output_, sizeof(output_), used, ",")) return false;
            if (status) {
                char age[24] = "null";
                if (m.motionFresh && view->nowUs >= m.motionObservedUs)
                    std::snprintf(age, sizeof(age), "%llu", static_cast<unsigned long long>((view->nowUs - m.motionObservedUs) / 1000));
                if (!append(output_, sizeof(output_), used,
                    "{\"address\":%u,\"current\":%s,\"motion_fresh\":%s,\"io_fresh\":%s,\"feedback_fresh\":%s,\"raw_alarm\":%u,\"raw_motion\":%u,\"raw_inputs\":%u,\"position_known\":%s,\"raw_position\":%lu,\"age_ms\":%s,\"settling\":%s,\"settle_until_us\":%llu,\"reserved\":%s}",
                    m.address, boolean(m.current), boolean(m.motionFresh), boolean(m.ioFresh), boolean(m.feedbackFresh),
                    m.rawAlarm, m.rawMotion, m.rawInputs, boolean(m.positionKnown), static_cast<unsigned long>(m.rawPosition), age,
                    boolean(m.settling), static_cast<unsigned long long>(m.settleUntilUs), boolean(m.reserved))) return false;
            } else if (!append(output_, sizeof(output_), used,
                "{\"address\":%u,\"target\":%lu,\"generation\":%lu,\"configuration_generation\":%lu,\"current\":%s,\"identity_known\":%s,\"raw_model\":%u,\"raw_version\":%u,\"raw_active_node\":%u,\"config_known\":%s,\"profile_known\":%s,\"profile\":[%u,%u,%u,%u,%u,%u],\"inputs\":[%u,%u,%u,%u],\"outputs\":[%u,%u],\"start_speed_relation_required\":%s,\"start_speed_relation_valid\":%s}",
                m.address, static_cast<unsigned long>(m.target.id), static_cast<unsigned long>(m.target.generation),
                static_cast<unsigned long>(m.configurationGeneration), boolean(m.current), boolean(m.identityKnown),
                m.rawModel, m.rawVersion, m.rawActiveNode, boolean(m.configKnown), boolean(m.profileKnown),
                m.profile[0], m.profile[1], m.profile[2], m.profile[3], m.profile[4], m.profile[5],
                static_cast<unsigned>(m.inputs[0]), static_cast<unsigned>(m.inputs[1]), static_cast<unsigned>(m.inputs[2]),
                static_cast<unsigned>(m.inputs[3]), static_cast<unsigned>(m.outputs[0]), static_cast<unsigned>(m.outputs[1]),
                boolean(m.startSpeedRelationRequired), boolean(m.startSpeedRelationValid))) return false;
            if (!status) {
                --used; // Extend this member without copying its full configuration to the stack.
                const auto& reference = m.reference;
                if (!wiringSources(output_, sizeof(output_), used, "input_sources", m.inputSources, 4, nullptr, 0) ||
                    !wiringSources(output_, sizeof(output_), used, "output_sources", m.outputSources, 2, nullptr, 0) ||
                    !boardWiring(output_, sizeof(output_), used, m.board)) return false;
                if (!append(output_, sizeof(output_), used,
                    ",\"configuration_operation_id\":%lu,\"motion_operation_id\":%lu,\"feedback_operation_id\":%lu,\"reference_current\":%s,\"reference\":{\"target\":%lu,\"address\":%u,\"generation\":%lu,\"configuration_generation\":%lu,\"native_known\":%s,\"native_position\":%lld,\"basis\":%u,\"source\":%u,\"observed_us\":%llu,\"maximum_age_us\":%llu},\"axis\":{\"ok\":true,\"code\":\"OK\",\"detail\":0",
                    static_cast<unsigned long>(m.configurationOperationId), static_cast<unsigned long>(m.motionOperationId), static_cast<unsigned long>(m.feedbackOperationId), boolean(m.referenceCurrent),
                    static_cast<unsigned long>(reference.target.id), reference.target.address, static_cast<unsigned long>(reference.target.generation),
                    static_cast<unsigned long>(reference.configurationGeneration), boolean(reference.nativeKnown), static_cast<long long>(reference.nativePosition),
                    static_cast<unsigned>(reference.basis), static_cast<unsigned>(reference.source), static_cast<unsigned long long>(reference.observedUs), static_cast<unsigned long long>(reference.maximumAgeUs))) return false;
                groupAxisView_.configuration = m.axis;
                if (!axisView(output_, sizeof(output_), used, groupAxisView_, false) || !append(output_, sizeof(output_), used, "}")) return false;
            }
        }
        if (!append(output_, sizeof(output_), used, "]")) return false;
        const auto& plan = view->plan;
        if (!append(output_, sizeof(output_), used,
            ",\"plan\":{\"active\":%s,\"declaration\":%lu,\"binding_generation\":%lu,\"count\":%u,\"start\":\"%s\",\"on_failure\":\"%s\",\"members\":[",
            boolean(view->planActive), static_cast<unsigned long>(plan.declaration), static_cast<unsigned long>(plan.bindingGeneration), static_cast<unsigned>(plan.count),
            plan.start == GroupStartMode::STAGED ? "staged" : "sequential", plan.onFailure == GroupFailurePolicy::LEAVE ? "leave" :
            plan.onFailure == GroupFailurePolicy::STOP_NORMAL ? "stop_normal" : plan.onFailure == GroupFailurePolicy::STOP_FAST ? "stop_fast" : "none")) return false;
        for (std::size_t i = 0; i < plan.count && i < GROUP_CAPACITY; ++i) {
            if (!append(output_, sizeof(output_), used, "%s{\"address\":%u,\"request\":", i ? "," : "", plan.members[i].address) ||
                !groupIntent(output_, sizeof(output_), used, plan.members[i].move) || !append(output_, sizeof(output_), used, "}")) return false;
        }
        if (!append(output_, sizeof(output_), used, "]}")) return false;
    }
    if (!append(output_, sizeof(output_), used, "}")) return false;
    emit();
    return true;
}

#include "ProfileCandidateConsole.h"
#include "TargetPairConsole.h"

bool Console::reportGroup(uint32_t id, uint32_t operationId, const GroupResult& result,
                          const HostTuple* tuple, uint32_t serialGeneration) noexcept {
    setReportSerial(tuple, serialGeneration);
    if (outputPending() || result.pending || result.operationId != operationId) return false;
    for (auto& item : outstanding_) if (item.commandId == id && item.operationId == operationId && !item.transferred) {
        outputFormat_ = item.format;
        syntax_ = helpCommand_ = nullptr;
        if (!formatGroup(id, id, operationId, result, false)) {
            // A complete line is required; report the bounded failure once.
            error(id, groupCommandName(result.kind), "output_full");
            if (outputPending_) pendingTerminalOperation_ = operationId; else untrack(operationId);
        }
        if (item.operationId == operationId) item.transferred = true;
        return true;
    }
    return false;
}

bool Console::formatGroup(uint32_t id, uint32_t commandId, uint32_t operationId,
                          const GroupResult& r, bool inspection) noexcept {
    std::size_t used = 0;
    const bool move = r.kind == GroupOperationKind::MOVE;
    if (!append(output_, sizeof(output_), used,
        "{\"type\":\"%s\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"command_id\":%lu,\"operation_id\":%lu,\"group_kind\":\"%s\",\"ok\":%s,\"state\":\"%s\",\"declaration\":%lu,\"binding_generation\":%lu,\"aborted\":%s,\"failed_address\":%u,\"failed_check\":\"%s\",\"started_us\":%llu,\"finished_us\":%llu,\"count\":%u",
        inspection ? "reply" : "group", static_cast<unsigned long>(id), inspection ? "result" : groupCommandName(r.kind),
        static_cast<unsigned long>(commandId), static_cast<unsigned long>(operationId), groupKindName(r.kind), boolean(r.ok),
        r.pending ? "active" : r.ok ? "succeeded" : "failed", static_cast<unsigned long>(r.declaration),
        static_cast<unsigned long>(r.bindingGeneration), boolean(r.aborted), r.failedAddress, r.failedCheck,
        static_cast<unsigned long long>(r.startedUs), static_cast<unsigned long long>(r.finishedUs), static_cast<unsigned>(r.count))) return false;
    if (r.kind == GroupOperationKind::STOP && !append(output_, sizeof(output_), used, ",\"stop_policy\":\"%s\"",
        r.stop == Core::StopBehavior::DIRECT ? "fast" : "normal")) return false;
    if (move) {
        // Spreads cover members whose start write completed or whose first RUNNING
        // report arrived. RUNNING bounds are poll reply closures, not motion onset.
        bool txKnown = false, runningKnown = false;
        uint64_t txFirst = 0, txLast = 0, runningFirst = 0, runningLast = 0;
        for (uint8_t i = 0; i < r.count && i < GROUP_CAPACITY; ++i) {
            const auto& m = r.members[i];
            if (m.start != GroupStart::NOT_SENT && m.startTxComplete && m.startTxEndUs) {
                txFirst = txKnown ? std::min(txFirst, m.startTxEndUs) : m.startTxEndUs;
                txLast = txKnown ? std::max(txLast, m.startTxEndUs) : m.startTxEndUs;
                txKnown = true;
            }
            if (m.runningObserved && m.runningLatestUs) {
                runningFirst = runningKnown ? std::min(runningFirst, m.runningEarliestUs) : m.runningEarliestUs;
                runningLast = runningKnown ? std::max(runningLast, m.runningLatestUs) : m.runningLatestUs;
                runningKnown = true;
            }
        }
        char txSpread[24] = "null", runningSpread[24] = "null";
        if (txKnown) std::snprintf(txSpread, sizeof(txSpread), "%llu", static_cast<unsigned long long>(txLast - txFirst));
        if (runningKnown && runningLast >= runningFirst)
            std::snprintf(runningSpread, sizeof(runningSpread), "%llu", static_cast<unsigned long long>(runningLast - runningFirst));
        const auto& p = r.move.move.position;
        if (r.individual) {
            if (!append(output_, sizeof(output_), used, ",\"individual\":true,\"request\":{\"start\":\"%s\"},\"on_failure\":\"%s\",\"start_tx_spread_us\":%s,\"running_bound_spread_us\":%s",
                r.move.start == GroupStartMode::STAGED ? "staged" : "sequential", groupPolicyName(r.move.onFailure), txSpread, runningSpread)) return false;
        } else if (!append(output_, sizeof(output_), used,
            ",\"request\":{\"relative\":true,\"value\":[%lld,%llu],\"unit\":\"%s\",\"frame\":%u,\"speed_rpm\":%u,\"setup\":\"%s\",\"start\":\"%s\"},\"on_failure\":\"%s\",\"start_tx_spread_us\":%s,\"running_bound_spread_us\":%s",
            static_cast<long long>(p.value.numerator), static_cast<unsigned long long>(p.value.denominator), unitName(p.unit),
            static_cast<unsigned>(p.frame), r.move.move.speedRpm,
            r.move.move.setup == Core::MoveSetup::VERIFY_AND_UPDATE ? "verify" : r.move.move.setup == Core::MoveSetup::USE_STORED ? "stored" : "write",
            r.move.start == GroupStartMode::STAGED ? "staged" : "sequential",
            groupPolicyName(r.move.onFailure), txSpread, runningSpread)) return false;
    }
    if (!append(output_, sizeof(output_), used, ",\"members\":[")) return false;
    for (uint8_t i = 0; i < r.count && i < GROUP_CAPACITY; ++i) {
        const auto& m = r.members[i];
        if ((i && !append(output_, sizeof(output_), used, ",")) ||
            !append(output_, sizeof(output_), used, "{\"address\":%u,\"operation_id\":%lu,\"admission\":\"%s\",\"status\":\"%s\",\"detail\":%ld",
                m.address, static_cast<unsigned long>(m.operationId), memberAdmission(m.operationId, m.admission),
                Core::errToString(m.status.code), static_cast<long>(m.status.detail))) return false;
        bool fits = true;
        switch (r.kind) {
        case GroupOperationKind::SET:
            fits = append(output_, sizeof(output_), used,
                ",\"join\":\"%s\",\"read_state\":\"%s\",\"raw_model\":%u,\"raw_version\":%u,\"raw_active_node\":%u,\"config_known\":%s,\"profile_known\":%s}",
                groupJoinName(m.join), readState(m.readState), m.rawModel, m.rawVersion, m.rawActiveNode,
                boolean(m.configKnown), boolean(m.profileKnown));
            break;
        case GroupOperationKind::READ_STATE:
            fits = append(output_, sizeof(output_), used,
                ",\"read_state\":\"%s\",\"state_known\":%s,\"raw_alarm\":%u,\"raw_motion\":%u,\"raw_inputs\":%u,\"position_known\":%s,\"raw_position\":%lu}",
                readState(m.readState), boolean(m.stateKnown), m.rawAlarm, m.rawMotion, m.rawInputs,
                boolean(m.positionKnown), static_cast<unsigned long>(m.rawPosition));
            break;
        case GroupOperationKind::STOP:
            fits = append(output_, sizeof(output_), used,
                ",\"state\":\"%s\",\"outcome\":\"%s\",\"execution\":\"%s\",\"completion\":\"%s\",\"uncertain\":%s,\"raw_alarm\":%u,\"raw_motion\":%u}",
                actionStateName(m.state), motorOutcome(m.outcome), executionName(m.execution),
                m.completion == Core::ActionCompletion::OBSERVED ? "observed" : "not_observed", boolean(m.uncertain), m.rawAlarm, m.rawMotion);
            break;
        case GroupOperationKind::MOVE:
            fits = append(output_, sizeof(output_), used,
                ",\"start\":\"%s\",\"state\":\"%s\",\"outcome\":\"%s\",\"execution\":\"%s\",\"setup_execution\":\"%s\",\"completion\":\"%s\",\"uncertain\":%s,\"interrupted_by_stop\":%s,\"effective_native\":%lld,\"start_tx_complete\":%s,\"start_tx_end_us\":%llu,\"start_tx_uncertainty_us\":%lu,\"running_observed\":%s,\"running_earliest_us\":%llu,\"running_latest_us\":%llu,\"stop_operation_id\":%lu,\"stop_admission\":\"%s\",\"stop_state\":\"%s\",\"stop_execution\":\"%s\",\"stop_completion\":\"%s\"",
                groupStartName(m.start), actionStateName(m.state), motorOutcome(m.outcome), executionName(m.execution),
                executionName(m.setupExecution), m.completion == Core::ActionCompletion::OBSERVED ? "observed" : "not_observed",
                boolean(m.uncertain), boolean(m.interruptedByStop), static_cast<long long>(m.effectiveNative),
                boolean(m.startTxComplete), static_cast<unsigned long long>(m.startTxEndUs), static_cast<unsigned long>(m.startTxUncertaintyUs),
                boolean(m.runningObserved), static_cast<unsigned long long>(m.runningEarliestUs), static_cast<unsigned long long>(m.runningLatestUs),
                static_cast<unsigned long>(m.stopOperationId), memberAdmission(m.stopOperationId, m.stopAdmission),
                actionStateName(m.stopState), executionName(m.stopExecution),
                m.stopCompletion == Core::ActionCompletion::OBSERVED ? "observed" : "not_observed") &&
                append(output_, sizeof(output_), used,
                ",\"stage\":\"%s\",\"stage_execution\":\"%s\",\"stage_readback\":\"%s\",\"stage_tx_complete\":%s,\"stage_tx_end_us\":%llu,\"stage_read_latest_us\":%llu,\"stage_status\":\"%s\",\"stage_detail\":%ld}",
                m.stageState == Core::ActionState::EMPTY ? "not_attempted" : m.stageState == Core::ActionState::SUCCEEDED ? "staged" :
                m.stageState == Core::ActionState::ACTIVE ? "active" : "failed",
                executionName(m.stageExecution), stageReadbackName(m.stageReadback), boolean(m.stageTxComplete),
                static_cast<unsigned long long>(m.stageTxEndUs), static_cast<unsigned long long>(m.stageReadLatestUs),
                Core::errToString(m.stageStatus.code), static_cast<long>(m.stageStatus.detail));
            if (fits && r.individual) {
                --used;
                fits = append(output_, sizeof(output_), used, ",\"request\":") &&
                    groupIntent(output_, sizeof(output_), used, m.request) && append(output_, sizeof(output_), used, "}");
            }
            break;
        }
        if (!fits) return false;
    }
    if (!append(output_, sizeof(output_), used, "]}") || !appendReportSerial(used)) return false;
    emit(inspection ? 0 : operationId);
    return true;
}

}} // namespace MotorControlRSExample::Probe
