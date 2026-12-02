/** @file Settings.h
 * @brief Bounded LC57BK settings update with prior read and checked readback.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Actions.h"
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Segments.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {

constexpr uint8_t SETTINGS_MAX_STEPS = 5;
constexpr uint8_t SETTINGS_REQUEST_BYTES = 23;
constexpr uint8_t NATIVE_SETTINGS_MAX_STEPS = SETTINGS_MAX_STEPS + 2;
constexpr uint8_t SETTINGS_MAX_WORDS = 7;

enum class InputTerminal : uint8_t { DI1, DI2, DI3, DI4 };

/** The caller must physically or independently inhibit external triggers and
 * exclude other configuration/motion writers for the entire update, including
 * after a partial write. A DI sample only checks the expected raw levels. */
struct SettingsPrerequisites {
    ActionBinding binding;
    ReadQualification qualification;
    bool inputTriggerInhibited = false;
    uint8_t inputMask = 0, inputValue = 0;
    uint64_t maximumAgeUs = 0;
};
enum class SettingsPhase : uint8_t { INPUT_CONFIGURATION, INPUT_STATE, PRIOR, WRITE, READBACK, REQUIREMENT, SECOND_REQUIREMENT };
struct PreparedSettings {
    ActionBinding binding;
    uint32_t operationId = 0;
    uint8_t step = 0, function = 0;
    uint16_t reg = 0, count = 0, value = 0;
    SingleWrite singleWrite = SingleWrite::SETTING;
    uint8_t bytes[SETTINGS_REQUEST_BYTES] = {};
    std::size_t length = 0;
    uint64_t deadlineUs = 0;
};

struct SettingsContext {
    SettingsPrerequisites prerequisites;
    uint32_t operationId = 0;
    uint64_t servicedUs = 0, deadlineUs = 0, writeDeadlineUs = 0;
    uint64_t readbackDelayUs = 0, readbackEligibleUs = 0;
    uint8_t step = 0, count = 0;
    uint16_t reg = 0, priorRegister = 0;
    SingleWrite singleWrite = SingleWrite::SETTING;
    ActionBinding readbackBinding; ///< A different endpoint only for address commissioning.
    SettingsPhase phase = SettingsPhase::INPUT_CONFIGURATION;
    ActionState state = ActionState::EMPTY;
    ActionOutcome outcome = ActionOutcome::NONE;
    Status status;
    uint16_t candidate[SETTINGS_MAX_WORDS] = {};
    uint16_t previous[SETTINGS_MAX_WORDS] = {};
    uint16_t readback[SETTINGS_MAX_WORDS] = {};
    uint16_t rawAssignments[INPUT_COUNT] = {}, rawInputPolarity = 0, rawOutputPolarity = 0, rawInputs = 0;
    bool readOnly = false, coordinateAffecting = false;
    uint16_t requiredRegister = 0, requiredValue = 0;
    uint16_t secondRegister = 0, secondValue = 0;
    uint16_t modeSensitiveMask = 0, restrictedChangeMask = 0;
    uint8_t inputPolarityMask = 0, expectedInputPolarity = 0;
    uint16_t requiredInputs[INPUT_COUNT] = {};
    uint16_t candidateMask = UINT16_MAX, outputPolarityMask = 0, expectedOutputPolarity = 0;
    bool expectPrevious = false;
    uint16_t expectedPrevious = 0;
    bool previousKnown = false, readbackKnown = false, verified = false;
    ActionStepObservation writeEvidence, lastEvidence, readbackEvidence;
};

/** Stage seven validated words. No trigger or save is part of this operation. */
Status prepareSegmentSettings(SettingsContext&, const SegmentCandidate&, const SettingsPrerequisites&,
                              uint32_t operationId, uint64_t nowUs, uint64_t deadlineUs) noexcept;
/** Assign the external position trigger (32) or a selector (40..42).
 * Qualification and enactment of a physical input edge belong to the caller. */
Status prepareSegmentInputSettings(SettingsContext&, InputTerminal, InputFunction, uint16_t expectedPrevious,
                                   const SettingsPrerequisites&,
                                   uint32_t operationId, uint64_t nowUs, uint64_t deadlineUs) noexcept;
/** Treat context fields as read-only between calls. Preparation and invalid
 * events leave outputs untouched. Settle each request before advancing. */
Status nextSettings(const SettingsContext&, uint64_t nowUs, PreparedSettings&) noexcept;
Status advanceSettings(SettingsContext&, const ActionResponse&, uint64_t nowUs) noexcept;

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
