// SPDX-License-Identifier: MIT
#include "HomeConsoleFormat.h"
#include "ConsoleReport.h"

namespace MotorControlRSExample { namespace Probe { namespace HomeConsole {
namespace Core = MotorControlRS;
namespace Ess = MotorControlRS::ESS_RS;
using ConsoleReport::append;
using ConsoleReport::boolean;
using ConsoleReport::hex;
using ConsoleReport::executionName;
using ConsoleReport::motorOutcome;
namespace {
unsigned methodReason(const Ess::HomeMethodDescriptor& method) {
    if (method.support == Ess::HomeSupport::UNIMPLEMENTED) return 0;
    if (static_cast<int>(method.method) < 0) return 1;
    switch (method.method) {
    case Ess::HomingMethod::METHOD_33: return 3;
    case Ess::HomingMethod::METHOD_34: return 4;
    case Ess::HomingMethod::METHOD_35: return 5;
    case Ess::HomingMethod::METHOD_1: return 6;
    case Ess::HomingMethod::METHOD_2: return 7;
    case Ess::HomingMethod::METHOD_17: return 8;
    case Ess::HomingMethod::METHOD_3: return 9;
    case Ess::HomingMethod::METHOD_4: return 10;
    case Ess::HomingMethod::METHOD_5: return 11;
    case Ess::HomingMethod::METHOD_6: return 12;
    case Ess::HomingMethod::METHOD_19: return 13;
    case Ess::HomingMethod::METHOD_20: return 14;
    case Ess::HomingMethod::METHOD_21: return 15;
    case Ess::HomingMethod::METHOD_22: return 16;
    case Ess::HomingMethod::METHOD_7: return 17;
    case Ess::HomingMethod::METHOD_8: return 18;
    case Ess::HomingMethod::METHOD_9: return 19;
    case Ess::HomingMethod::METHOD_10: return 20;
    case Ess::HomingMethod::METHOD_23: return 21;
    case Ess::HomingMethod::METHOD_24: return 22;
    case Ess::HomingMethod::METHOD_25: return 23;
    case Ess::HomingMethod::METHOD_26: return 24;
    case Ess::HomingMethod::METHOD_11: return 25;
    case Ess::HomingMethod::METHOD_12: return 26;
    case Ess::HomingMethod::METHOD_13: return 27;
    case Ess::HomingMethod::METHOD_14: return 28;
    case Ess::HomingMethod::METHOD_27: return 29;
    case Ess::HomingMethod::METHOD_28: return 30;
    case Ess::HomingMethod::METHOD_29: return 31;
    case Ess::HomingMethod::METHOD_30: return 32;
    case Ess::HomingMethod::METHOD_18: return 33;
    default: return 0;
    }
}
// Homing retains eight observations. One fixed column schema keeps every
// provenance field within the existing line bound, including 64-bit extremes.
bool homeEvidence(char* output, std::size_t capacity, std::size_t& used, const Ess::ActionEvidence& e) {
    char raw[Ess::ACTION_MAX_REPLY_BYTES * 2 + 1]; hex(e.raw, e.length, raw, sizeof(raw));
    return append(output, capacity, used,
        "[%u,%u,\"%s\",%u,%u,%s,%s,%s,%s,%llu,%llu,%llu,%ld,\"%s\",%ld,%u]",
        e.step, static_cast<unsigned>(e.event), raw, static_cast<unsigned>(e.receivedLength), static_cast<unsigned>(e.txAccepted),
        boolean(e.txComplete), boolean(e.responseConfirmed), boolean(e.qualified), boolean(e.executionUnknown),
        static_cast<unsigned long long>(e.earliestUs), static_cast<unsigned long long>(e.latestUs), static_cast<unsigned long long>(e.deliveredUs),
        static_cast<long>(e.transportDetail), Core::errToString(e.status.code), static_cast<long>(e.status.detail), static_cast<unsigned>(e.frameError));
}
}
bool formatResult(char* output, std::size_t capacity, std::size_t& used,
                  uint32_t id, uint32_t commandId, uint32_t operationId,
                  const Ess::HomeContext& c, bool inspection, bool interruptedByStop) noexcept {
    used = 0;
    const bool ok = c.state == Core::ActionState::SUCCEEDED && c.completion == Core::ActionCompletion::OBSERVED;
    return append(output, capacity, used,
        "{\"type\":\"%s\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"command_id\":%lu,\"operation_id\":%lu,\"home\":true,\"read_kind\":null,\"action_kind\":null,\"move_kind\":null,\"capture_read\":false,\"recovery\":false,\"ok\":%s,\"state\":\"%s\",\"outcome\":\"%s\",\"status\":\"%s\",\"detail\":%ld,\"setup_execution\":\"%s\",\"execution\":\"%s\",\"completion\":\"%s\",\"target\":%lu,\"address\":%u,\"generation\":%lu,\"configuration_generation\":%lu,\"started_us\":%llu,\"deadline_us\":%llu,\"serviced_us\":%llu,\"polls\":%u,\"phase\":%u,\"method\":%d,\"staging_words\":[%u,%u,%u,%u,%u,%u],\"staging_applied\":%s,\"uncertain\":%s,\"running_observed\":%s,\"homed_low_observed\":%s,\"observation_known\":%s,\"raw_alarm\":%u,\"raw_motion\":%u,\"raw_position_words\":[%u,%u],\"offset\":%ld,\"expected_position\":%ld,\"expected_known\":%s,\"end_known\":%s,\"end_position\":%ld,\"interrupted_by_stop\":%s,\"prerequisites\":{\"observed_us\":%llu,\"maximum_age_us\":%llu,\"raw_motion\":%u,\"auxiliary\":%u,\"offset_qualified\":%s,\"offset_order\":%u,\"reference_semantics_qualified\":%s,\"qualified_parameters\":[%d,%u,%u,%u]},\"completion_observed_us\":%llu,\"evidence_columns\":[\"step\",\"event\",\"raw_hex\",\"received_length\",\"tx_accepted\",\"tx_complete\",\"response_confirmed\",\"qualified\",\"execution_unknown\",\"earliest_us\",\"latest_us\",\"delivered_us\",\"transport_detail\",\"status\",\"detail\",\"frame_error\"],\"staging_evidence\":",
        inspection ? "reply" : "home", static_cast<unsigned long>(id), inspection ? "result" : "home",
        static_cast<unsigned long>(commandId), static_cast<unsigned long>(operationId), boolean(ok),
        c.state == Core::ActionState::SUCCEEDED ? "succeeded" : "failed", motorOutcome(c.outcome), Core::errToString(c.status.code), static_cast<long>(c.status.detail),
        executionName(c.setupExecution), executionName(c.execution), c.completion == Core::ActionCompletion::OBSERVED ? "observed" : "not_observed",
        static_cast<unsigned long>(c.target.id), c.target.address, static_cast<unsigned long>(c.target.generation), static_cast<unsigned long>(c.request.configurationGeneration),
        static_cast<unsigned long long>(c.startedUs), static_cast<unsigned long long>(c.deadlineUs), static_cast<unsigned long long>(c.servicedUs), c.polls, static_cast<unsigned>(c.phase), static_cast<int>(c.request.method),
        c.words[0], c.words[1], c.words[2], c.words[3], c.words[4], c.words[5], boolean(c.stagingApplied), boolean(c.uncertain), boolean(c.runningObserved), boolean(c.homedLowObserved), boolean(c.observationKnown),
        c.rawAlarm, c.rawMotion, c.rawPositionWords[0], c.rawPositionWords[1],
        static_cast<long>(c.request.offset), static_cast<long>(c.expectedPosition), boolean(c.expectedKnown), boolean(c.endKnown), static_cast<long>(c.endPosition), boolean(interruptedByStop),
        static_cast<unsigned long long>(c.prerequisites.observedUs), static_cast<unsigned long long>(c.prerequisites.maximumAgeUs), c.prerequisites.rawMotion, static_cast<unsigned>(c.prerequisites.auxiliary),
        boolean(c.prerequisites.offsetQualified), static_cast<unsigned>(c.prerequisites.offsetOrder),
        boolean(c.prerequisites.referenceSemanticsQualified), static_cast<int>(c.prerequisites.qualifiedMethod),
        c.prerequisites.qualifiedSearchSpeed, c.prerequisites.qualifiedReturnSpeed, c.prerequisites.qualifiedRampTime, static_cast<unsigned long long>(c.completionObservedUs)) &&
        homeEvidence(output, capacity, used, c.stagingEvidence) && append(output, capacity, used, ",\"trigger_evidence\":") &&
        homeEvidence(output, capacity, used, c.triggerEvidence) && append(output, capacity, used, ",\"activity_evidence\":") &&
        homeEvidence(output, capacity, used, c.activityEvidence) && append(output, capacity, used, ",\"low_evidence\":") &&
        homeEvidence(output, capacity, used, c.lowEvidence) && append(output, capacity, used, ",\"last_observation\":") &&
        homeEvidence(output, capacity, used, c.lastObservation) && append(output, capacity, used, ",\"completion_evidence\":") &&
        homeEvidence(output, capacity, used, c.completionEvidence) && append(output, capacity, used, ",\"zero_evidence\":") &&
        homeEvidence(output, capacity, used, c.zeroEvidence) && append(output, capacity, used, ",\"failure_evidence\":") &&
        homeEvidence(output, capacity, used, c.failureEvidence) && append(output, capacity, used,
            ",\"qualification_revoked\":%s,\"inputs_observed\":%s,\"raw_inputs\":%u,\"qualification\":{\"qualified_us\":%llu,\"maximum_age_us\":%llu,\"observe_inputs\":%s,\"io_observed_us\":%llu,\"readback_observed_us\":%llu,\"raw_inputs\":%u,\"input_functions\":[%u,%u,%u,%u],\"input_polarity\":%u,\"input_wiring\":[%u,%u,%u,%u],\"available_inputs\":%u}}",
            boolean(c.qualificationRevoked), boolean(c.inputsObserved), c.rawInputs,
            static_cast<unsigned long long>(c.prerequisites.qualifiedUs), static_cast<unsigned long long>(c.prerequisites.qualificationMaximumAgeUs),
            boolean(c.prerequisites.observeInputs), static_cast<unsigned long long>(c.prerequisites.ioObservedUs),
            static_cast<unsigned long long>(c.prerequisites.readbackObservedUs), c.prerequisites.rawInputs,
            c.prerequisites.inputFunctions[0], c.prerequisites.inputFunctions[1], c.prerequisites.inputFunctions[2], c.prerequisites.inputFunctions[3], c.prerequisites.inputPolarity,
            static_cast<unsigned>(c.prerequisites.inputWiring[0]), static_cast<unsigned>(c.prerequisites.inputWiring[1]),
            static_cast<unsigned>(c.prerequisites.inputWiring[2]), static_cast<unsigned>(c.prerequisites.inputWiring[3]), c.prerequisites.availableInputs);
}
bool formatMethods(char* output, std::size_t capacity, std::size_t& used, uint32_t id) noexcept {
    used = 0;
    bool fits = append(output, capacity, used,
        "{\"type\":\"reply\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"home\",\"ok\":true,\"methods\":[", static_cast<unsigned long>(id));
    for (uint8_t i = 0; fits && i < Ess::HOME_METHOD_COUNT; ++i) {
        const auto* method = Ess::homeMethodAt(i);
        fits = method && append(output, capacity, used,
            "%s{\"method\":%d,\"support\":\"%s\",\"inputs\":%u,\"index\":%s,\"moves\":%s,\"reason\":%u}",
            i ? "," : "", static_cast<int>(method->method),
            method->support == Ess::HomeSupport::IMPLEMENTED ? "implemented" : method->support == Ess::HomeSupport::UNIMPLEMENTED ? "unimplemented" : "unresolved",
            method->requiredInputs, boolean(method->requiresIndex), boolean(method->moves),
            methodReason(*method));
    }
    fits = fits && append(output, capacity, used, "],\"reasons\":{\"0\":\"switch_edges_and_return_pending\",\"1\":\"collision_encoding_and_parameter_conflicts\",\"3\":\"negative_internal_index_search\",\"4\":\"positive_internal_index_search\",\"5\":\"current_position_origin\",\"6\":\"negative_limit_then_index\",\"7\":\"positive_limit_then_index\",\"8\":\"negative_limit_release\",\"9\":\"origin_falling_negative_then_index\",\"10\":\"origin_rising_positive_then_index\",\"11\":\"origin_falling_positive_then_index\",\"12\":\"origin_rising_negative_then_index\",\"13\":\"origin_falling_negative\",\"14\":\"origin_rising_positive\",\"15\":\"origin_falling_positive\",\"16\":\"origin_rising_negative\",\"17\":\"positive_limit_origin_falling_negative_then_index\",\"18\":\"positive_limit_origin_rising_positive_then_index\",\"19\":\"positive_limit_origin_rising_negative_then_index\",\"20\":\"positive_limit_origin_falling_positive_then_index\",\"21\":\"positive_limit_origin_falling_negative\",\"22\":\"positive_limit_origin_rising_positive\",\"23\":\"positive_limit_origin_rising_negative\",\"24\":\"positive_limit_origin_falling_positive\",\"25\":\"negative_limit_origin_falling_positive_then_index\",\"26\":\"negative_limit_origin_rising_negative_then_index\",\"27\":\"negative_limit_origin_rising_positive_then_index\",\"28\":\"negative_limit_origin_falling_negative_then_index\",\"29\":\"negative_limit_origin_falling_positive\",\"30\":\"negative_limit_origin_rising_negative\",\"31\":\"negative_limit_origin_rising_positive\",\"32\":\"negative_limit_origin_falling_negative\",\"33\":\"positive_limit_release\"},\"physical_qualified\":false,\"offset\":\"zero_or_measured_encoding\",\"auxiliary\":7,\"auxiliary_choices\":[0,1,2,3,4,5,6,7,8,9,10,11],\"auxiliary_method_35\":[7,6]}");
    return fits;
}
}}}
