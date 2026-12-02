// SPDX-License-Identifier: MIT
#pragma once
#include "MotorControlRS/ActionOperation.h"
#include <cstring>

namespace MotorControlRS { namespace ActionDetail {
// Caller validates the envelope and supplies disjoint, bounded destination storage.
template<class Evidence>
void copy(Evidence& evidence, const ActionEvent& supplied, uint64_t now) noexcept {
    const auto& event = supplied.transport;
    evidence.event = event.kind; evidence.txAccepted = event.txAccepted; evidence.txComplete = supplied.txComplete;
    evidence.responseConfirmed = supplied.responseConfirmed; evidence.executionUnknown = event.executionUnknown;
    evidence.qualified = event.qualified; evidence.earliestUs = event.earliestUs; evidence.latestUs = event.latestUs;
    evidence.deliveredUs = now; evidence.transportDetail = event.transportDetail;
    evidence.receivedLength = event.length;
    evidence.length = event.length < sizeof(evidence.raw) ? event.length : sizeof(evidence.raw);
    if (evidence.length) std::memcpy(evidence.raw, event.frame, evidence.length);
}
template<class Evidence, class Rejection>
ActionExecution writeExecution(const Evidence& evidence, bool confirmed, Rejection documented) {
    if (!evidence.txAccepted && !evidence.executionUnknown) return ActionExecution::NOT_TRANSMITTED;
    if (!confirmed) return ActionExecution::UNKNOWN;
    if (evidence.status) return ActionExecution::ACKNOWLEDGED;
    if (evidence.status.code == Err::EXCEPTION && documented(evidence.status.detail))
        return ActionExecution::REJECTED;
    return ActionExecution::UNKNOWN;
}
}}
