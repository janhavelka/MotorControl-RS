// SPDX-License-Identifier: MIT
#pragma once
#include "MotorControlRS/profiles/ess_rs/Actions.h"
#include "../../ActionEvidence.h"

namespace MotorControlRS { namespace ESS_RS { namespace Detail {
// The sequence has validated the envelope and default-initialized its local
// evidence object. Copy before parsing/publication so a frame borrowed from
// retained context evidence stays readable. Status and frameError stay local
// to the sequence; this helper owns no validation or outcome policy.
inline void copyActionEvidence(ActionEvidence& evidence, const ActionEvent& supplied,
                               uint8_t step, uint64_t deliveredUs) noexcept {
    evidence.step = step;
    ActionDetail::copy(evidence, supplied, deliveredUs);
}
/** Shared classification of one settled ESS write reply. Evidence needs only the
 * transport fields common to ActionEvidence and DriverEvidence. An echo proves
 * acknowledgement only from a confirmed qualified frame without supplied execution
 * uncertainty. Function manual p12 documents 01..07, but 05 is a read-range error:
 * it is an unexpected reply to a write and does not establish that the drive refused
 * it. Undocumented codes likewise retain UNKNOWN. onTime means qualified closure
 * at or before the yielded transaction deadline. Delivery time does not change
 * that evidence; the caller separately checks the budget for continuation. */
template <class Evidence>
inline ActionExecution classifyWrite(const Evidence& evidence, bool onTime) noexcept {
    const bool confirmed = evidence.event == ReadEventKind::FRAME && evidence.qualified && evidence.responseConfirmed &&
        !evidence.executionUnknown && onTime;
    return ActionDetail::writeExecution(evidence, confirmed, [](int32_t code) { return code >= 1 && code <= 7 && code != 5; });
}
}}} // namespace MotorControlRS::ESS_RS::Detail
