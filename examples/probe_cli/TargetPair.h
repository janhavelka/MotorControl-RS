// SPDX-License-Identifier: MIT
#pragma once
#include <MotorControlRS/profiles/ess_rs/Position.h>
#include <MotorControlRS/profiles/ess_rs/Actions.h>

namespace MotorControlRSExample { namespace Probe {

enum class TargetPairKind : uint8_t { UPDATE, RESTORE, SETTLE };
enum class TargetPairState : uint8_t { NONE, RESTORE_DUE, UNRESOLVED, RESTORED };

/** Active target in native command pulses. UPDATE compares the checked prior
 * with expected and pins it under this operation ID. RESTORE and read-only
 * SETTLE name that source. Confirm external inhibition for each request. */
struct TargetPairRequest {
    TargetPairKind kind = TargetPairKind::UPDATE;
    uint8_t address = 0;
    bool triggersInhibited = false;
    int32_t expected = 0, target = 0;
    uint32_t sourceId = 0;
};

/** One operation on the high-word-first active pair. The source survives
 * result release until the original is confirmed. Execution describes FC10
 * only. A matching SETTLE read cannot confirm a missing acknowledgement. */
struct TargetPairResult {
    TargetPairRequest request;
    MotorControlRS::ReadTarget target;
    uint32_t operationId = 0, sourceId = 0, configurationGeneration = 0, serialGeneration = 0;
    MotorControlRS::ESS_RS::WordOrder wordOrder = MotorControlRS::ESS_RS::WordOrder::HIGH_WORD_FIRST;
    TargetPairState state = TargetPairState::NONE;
    bool pending = false, ok = false, unchanged = false, cancelled = false;
    bool priorKnown = false, readbackKnown = false, lastKnown = false;
    uint16_t original[2] = {}, candidate[2] = {}, before[2] = {}, readback[2] = {}, last[2] = {};
    MotorControlRS::ActionExecution execution = MotorControlRS::ActionExecution::NOT_TRANSMITTED;
    MotorControlRS::ESS_RS::ActionEvidence priorEvidence, writeEvidence, readEvidence;
    uint64_t startedUs = 0, deadlineUs = 0, finishedUs = 0;
    const char* error = "none";
};

}} // namespace MotorControlRSExample::Probe
