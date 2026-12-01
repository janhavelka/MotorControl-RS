// SPDX-License-Identifier: MIT
#pragma once
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Actions.h"
#include <cstring>

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 { namespace Detail {
inline ActionStepObservation actionEvidence(uint16_t reg, uint16_t value, bool write,
                                           const ActionEvent& supplied, uint64_t now) {
    const auto& event = supplied.transport;
    ActionStepObservation evidence;
    evidence.reg = reg; evidence.value = value; evidence.write = write;
    evidence.event = event.kind; evidence.txAccepted = event.txAccepted; evidence.txComplete = supplied.txComplete;
    evidence.responseConfirmed = supplied.responseConfirmed; evidence.executionUnknown = event.executionUnknown;
    evidence.qualified = event.qualified; evidence.earliestUs = event.earliestUs; evidence.latestUs = event.latestUs;
    evidence.deliveredUs = now; evidence.transportDetail = event.transportDetail;
    evidence.receivedLength = event.length;
    evidence.length = event.length < sizeof(evidence.raw) ? event.length : sizeof(evidence.raw);
    if (evidence.length) std::memcpy(evidence.raw, event.frame, evidence.length);
    return evidence;
}
inline ActionExecution writeExecution(const ActionStepObservation& evidence, bool confirmed) {
    if (!evidence.txAccepted && !evidence.executionUnknown) return ActionExecution::NOT_TRANSMITTED;
    if (!confirmed) return ActionExecution::UNKNOWN;
    if (evidence.status) return ActionExecution::ACKNOWLEDGED;
    if (evidence.status.code == Err::EXCEPTION && isDocumentedRejection(static_cast<uint8_t>(evidence.status.detail)))
        return ActionExecution::REJECTED;
    return ActionExecution::UNKNOWN;
}
}}} // namespace MotorControlRS::Lichuan_LC57BK_RS485::Detail
