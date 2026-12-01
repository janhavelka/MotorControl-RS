// SPDX-License-Identifier: MIT
#include "ProbeConsole.h"
#include "ConsoleNumbers.h"
#include "ConsoleReport.h"
#include <cstring>

namespace MotorControlRSExample { namespace Probe {
namespace {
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
    if (outputPending()) { ++inputDropped_; return; }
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
        "\"operation_id\":%lu,\"address\":%u,\"pending\":%s",
        inspection ? "reply" : "lc57_probe", LC57_PROFILE_ID, static_cast<unsigned long>(id),
        inspection ? "result" : "lc57-probe", static_cast<unsigned long>(commandId),
        static_cast<unsigned long>(operationId), address, boolean(pending))) return false;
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
