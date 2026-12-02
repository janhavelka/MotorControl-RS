// SPDX-License-Identifier: MIT
#pragma once
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Actions.h"
#include "../../ActionEvidence.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 { namespace Detail {
inline ActionStepObservation actionEvidence(uint16_t reg, uint16_t value, bool write,
                                           const ActionEvent& event, uint64_t now) {
    ActionStepObservation evidence;
    evidence.reg = reg; evidence.value = value; evidence.write = write;
    ActionDetail::copy(evidence, event, now);
    return evidence;
}
inline ActionExecution writeExecution(const ActionStepObservation& evidence, bool confirmed) {
    return ActionDetail::writeExecution(evidence, confirmed, isDocumentedRejection);
}
}}}
