// SPDX-License-Identifier: MIT
#pragma once
#include "ProbeConsole.h"
#include "ConsoleReport.h"

namespace MotorControlRSExample { namespace Probe {
inline const char* probeOutcome(MotorControlRS::ProbeOutcome value) {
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

template<class Result, class Format>
bool Console::reportFamilyResult(uint32_t id, uint8_t address, uint32_t operationId, const Result& result,
        const HostTuple* serial, uint32_t generation, Format format) noexcept {
    if (outputPending()) return false;
    setReportSerial(serial, generation);
    for (auto& item : outstanding_) {
        if (item.commandId != id || item.operationId != operationId || item.transferred) continue;
        outputFormat_ = item.format;
        syntax_ = helpCommand_ = nullptr;
        if (!(this->*format)(id, id, address, operationId, result, false, false)) return false;
        if (item.operationId == operationId) item.transferred = true;
        return true;
    }
    return false;
}

inline bool Console::familyHead(std::size_t& used, uint32_t id, uint32_t commandId, uint8_t address,
        uint32_t operationId, bool inspection, bool pending, const char* profile, const char* command,
        const char* type) noexcept {
    return ConsoleReport::append(output_, sizeof(output_), used,
        "{\"type\":\"%s\",\"profile\":\"%s\",\"id\":%lu,\"command\":\"%s\",\"command_id\":%lu,"
        "\"operation_id\":%lu,\"address\":%u,\"pending\":%s",
        inspection ? "reply" : type, profile, static_cast<unsigned long>(id),
        inspection ? "result" : command, static_cast<unsigned long>(commandId),
        static_cast<unsigned long>(operationId), address, ConsoleReport::boolean(pending));
}

inline bool Console::familyTail(std::size_t& used, uint32_t operationId, bool inspection, bool pending) noexcept {
    if (pending && !ConsoleReport::append(output_, sizeof(output_), used, ",\"ok\":true,\"result\":\"pending\"}"))
        return false;
    if (!appendReportSerial(used)) return false;
    emit(inspection ? 0 : operationId);
    return true;
}

template<class Result>
bool Console::formatFamilyProbe(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
        const Result& result, bool inspection, bool pending, const char* profile, const char* command,
        const char* type, const char* field, bool known, uint16_t value, unsigned frameError, uint32_t stopId) noexcept {
    using namespace ConsoleReport;
    std::size_t used = 0;
    if (!familyHead(used, id, commandId, address, operationId, inspection, pending, profile, command, type) ||
        !append(output_, sizeof(output_), used, ",\"interrupting_stop_id\":%lu", static_cast<unsigned long>(stopId)))
        return false;
    if (pending) return familyTail(used, operationId, inspection, true);
    const auto& obs = result.observation;
    const auto& p = obs.provenance;
    const bool ok = obs.outcome == MotorControlRS::ProbeOutcome::RESPONDER && !result.stale;
    char rx[2 * sizeof(p.raw) + 1], word[8] = "null";
    hex(p.raw, p.length, rx, sizeof(rx));
    if (known) std::snprintf(word, sizeof(word), "%u", value);
    if (!append(output_, sizeof(output_), used,
        ",\"ok\":%s,\"stale\":%s,\"owner_outcome\":\"%s\",\"reason\":\"%s\",\"cancellation\":\"%s\","
        "\"outcome\":\"%s\",\"execution\":\"%s\",\"status\":\"%s\",\"detail\":%ld,\"frame_error\":%u,"
        "\"confidence\":\"%s\",\"%s\":%s,\"manufacturer_confirmed\":false,\"exact_model_confirmed\":false,"
        "\"first\":%u,\"count\":1,\"target\":%lu,\"binding_generation\":%lu,\"timing_qualified\":%s,"
        "\"tx_accepted\":%u,\"rx_hex\":\"%s\",\"received_length\":%u,"
        "\"observed_earliest_us\":%llu,\"observed_latest_us\":%llu,\"delivered_us\":%llu}",
        boolean(ok), boolean(result.stale), outcomeName(result.outcome), Rtu::reasonName(result.reason),
        cancellationName(result.cancellation), probeOutcome(obs.outcome), executionName(obs.execution),
        MotorControlRS::errToString(obs.status.code), static_cast<long>(obs.status.detail), frameError,
        obs.confidence == MotorControlRS::ProbeConfidence::RESPONDER_ONLY ? "responder_only" : "none", field, word, static_cast<unsigned>(p.first),
        static_cast<unsigned long>(obs.target.id), static_cast<unsigned long>(obs.target.generation), boolean(p.qualified),
        static_cast<unsigned>(p.txAccepted), rx, static_cast<unsigned>(p.receivedLength),
        static_cast<unsigned long long>(p.earliestUs), static_cast<unsigned long long>(p.latestUs),
        static_cast<unsigned long long>(p.deliveredUs))) return false;
    return familyTail(used, operationId, inspection);
}
}}
