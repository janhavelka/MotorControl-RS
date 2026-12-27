// SPDX-License-Identifier: MIT
// Included in ProbeConsole.cpp inside the console namespace.
void Console::targetPairRoute(uint32_t id, const char* const* args, std::size_t count) noexcept {
    const char* command = "target-pair";
    if (!host_.targetPair) { error(id, command, "unavailable"); return; }
    TargetPairRequest request;
    uint32_t address = 0;
    const bool update = count == 5 && !std::strcmp(args[0], "update");
    const bool restore = count == 4 && !std::strcmp(args[0], "restore");
    const bool settle = count == 4 && !std::strcmp(args[0], "settle");
    if ((!update && !restore && !settle) || std::strcmp(args[count - 1], "triggers-inhibited") ||
        !number(args[1], address) || !address || address > 247 ||
        (update ? !nativeTarget(args[2], request.expected) || !nativeTarget(args[3], request.target) :
                  !number(args[2], request.sourceId) || !request.sourceId)) {
        error(id, command, "invalid_arguments"); return;
    }
    request.kind = update ? TargetPairKind::UPDATE : restore ? TargetPairKind::RESTORE : TargetPairKind::SETTLE;
    request.address = static_cast<uint8_t>(address);
    request.triggersInhibited = true;
    startTracked(id, command, request.address, [&](uint32_t& operationId) {
        return host_.targetPair(host_.context, id, request, operationId);
    });
}

bool Console::formatTargetPair(uint32_t id, uint32_t commandId, const TargetPairResult& r, bool inspection) noexcept {
    std::size_t used = 0;
    const char* kind = r.request.kind == TargetPairKind::UPDATE ? "update" :
                       r.request.kind == TargetPairKind::RESTORE ? "restore" : "settle";
    const char* state = r.state == TargetPairState::NONE ? "none" :
                        r.state == TargetPairState::RESTORE_DUE ? "restore_due" :
                        r.state == TargetPairState::RESTORED ? "restored" : "unresolved";
    if (!append(output_, sizeof(output_), used,
        "{\"type\":\"%s\",\"profile\":\"ess_rs\",\"id\":%lu,\"command\":\"%s\",\"command_id\":%lu,\"operation_id\":%lu,"
        "\"target_pair\":true,\"recovery\":false,\"pending\":%s,\"ok\":%s,\"result\":\"%s\",\"address\":%u,"
        "\"target\":%lu,\"target_generation\":%lu,\"configuration_generation\":%lu,\"serial_generation\":%lu,\"word_order\":%u,"
        "\"pair_kind\":\"%s\",\"pair_state\":\"%s\",\"source_id\":%lu,\"triggers_inhibited\":%s,\"expected\":%ld,\"requested\":%ld,"
        "\"unchanged\":%s,\"cancelled\":%s,\"execution\":\"%s\",\"error\":\"%s\","
        "\"started_us\":%llu,\"deadline_us\":%llu,\"finished_us\":%llu,\"prior_known\":%s,\"readback_known\":%s,\"last_known\":%s",
        inspection ? "reply" : "target_pair", static_cast<unsigned long>(id), inspection ? "result" : "target-pair",
        static_cast<unsigned long>(commandId), static_cast<unsigned long>(r.operationId), boolean(r.pending),
        boolean(r.pending || r.ok), r.pending ? "pending" : "done", r.target.address, static_cast<unsigned long>(r.target.id),
        static_cast<unsigned long>(r.target.generation), static_cast<unsigned long>(r.configurationGeneration),
        static_cast<unsigned long>(r.serialGeneration), static_cast<unsigned>(r.wordOrder), kind, state,
        static_cast<unsigned long>(r.sourceId), boolean(r.request.triggersInhibited), static_cast<long>(r.request.expected),
        static_cast<long>(r.request.target), boolean(r.unchanged), boolean(r.cancelled), executionName(r.execution), r.error,
        static_cast<unsigned long long>(r.startedUs), static_cast<unsigned long long>(r.deadlineUs),
        static_cast<unsigned long long>(r.finishedUs), boolean(r.priorKnown), boolean(r.readbackKnown), boolean(r.lastKnown))) return false;
    const uint16_t* pairs[] = {r.original, r.candidate, r.before, r.readback, r.last};
    const char* names[] = {"original", "candidate", "before", "readback", "last"};
    for (unsigned i = 0; i < 5; ++i)
        if (!append(output_, sizeof(output_), used, ",\"%s\":[%u,%u]", names[i], pairs[i][0], pairs[i][1])) return false;
    if (!append(output_, sizeof(output_), used, ",\"prior_evidence\":") ||
        !actionEvidence(output_, sizeof(output_), used, r.priorEvidence) ||
        !append(output_, sizeof(output_), used, ",\"write_evidence\":") ||
        !actionEvidence(output_, sizeof(output_), used, r.writeEvidence) ||
        !append(output_, sizeof(output_), used, ",\"readback_evidence\":") ||
        !actionEvidence(output_, sizeof(output_), used, r.readEvidence) ||
        !append(output_, sizeof(output_), used, "}") || !appendReportSerial(used)) return false;
    emit(inspection ? 0 : r.operationId);
    return true;
}

bool Console::reportTargetPair(uint32_t id, uint32_t operationId, const TargetPairResult& result,
                               const HostTuple* tuple, uint32_t serialGeneration) noexcept {
    setReportSerial(tuple, serialGeneration);
    if (outputPending() || result.pending || result.operationId != operationId) return false;
    for (auto& item : outstanding_) if (item.commandId == id && item.operationId == operationId && !item.transferred) {
        outputFormat_ = item.format; syntax_ = helpCommand_ = nullptr;
        if (!formatTargetPair(id, id, result, false)) return false;
        if (item.operationId == operationId) item.transferred = true;
        return true;
    }
    return false;
}
