// SPDX-License-Identifier: MIT
#pragma once
#include "Lc57AppFixture.h"

namespace {
using Field = LC57::NativeSetting;

inline void readySettings(const char* variant = "rc") {
    fresh();
    changeBaud(38400);
    writeResponseConfirmed = true;
    if (variant) {
        command(std::string("@1 lc57 qualify 2 variant ") + variant);
        contains(std::string("\"variant\":\"") + variant + "\"");
    }
    command("@2 lc57 qualify 2 stationary set");
    contains("\"stationary_qualified\":true");
}

inline Probe::Lc57SettingsCommand settingRequest(Field field, uint16_t value) {
    Probe::Lc57SettingsCommand request;
    request.kind = Probe::Lc57SettingsKind::NATIVE;
    request.native.field = field;
    request.native.readOnly = false;
    request.native.value = value;
    assert(inspectLc57SettingsPrerequisites(target(2), request.facts));
    request.facts.inputTriggerInhibited = true;
    return request;
}

inline uint32_t submitSetting(const Probe::Lc57SettingsCommand& request) {
    uint32_t id = 0;
    assert(submitLc57Settings(target(2), request, id) && id);
    return id;
}

inline Probe::Lc57SettingsResult finishSetting(uint32_t id) {
    Probe::Lc57SettingsResult result;
    for (unsigned i = 0; i < 300000; ++i) {
        if (copyLc57SettingsResult(id, result)) return result;
        step();
    }
    assert(false && "setting did not settle");
    return result;
}

inline void settingInputs(uint16_t input = 0) {
    readReply(0, 0x001F, 10, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    readReply(1, 0x030B, 1, {input});
}

inline void emitSettingResult(uint32_t id) {
    for (unsigned i = 0; i < 500 && (app->outputCount || app->console.outputPending()); ++i) step();
    assert(!app->outputCount && !app->console.outputPending());
    command("@5 result " + std::to_string(id));
    contains("\"settings_kind\":\"native_set\"");
    if (std::getenv("MOTORCONTROLRS_LC57_STAGE09_OUTPUT")) std::fputs(Serial.output.c_str(), stdout);
}

inline void retireSetting(uint32_t id) {
    assert(acknowledgeLc57SettingsDelivery(id));
    assert(releaseOperation(id));
}

inline void checkScalarRead(Field field, uint16_t address, uint16_t raw, bool known) {
    fresh();
    changeBaud(38400);
    auto request = settingRequest(field, 0);
    request.native.readOnly = true;
    request.facts.inputTriggerInhibited = false;
    const auto id = submitSetting(request);
    readReply(0, address, 1, {raw});
    const auto result = finishSetting(id);
    LC57::NativeSettingObservation observation;
    assert(LC57::getNativeSetting(result.settings, field, observation));
    assert(observation.raw == raw && observation.valueKnown == known && hardware.writes == 1);
    assert(result.settings.readOnly && result.settings.writeEvidence.execution == ActionExecution::NOT_TRANSMITTED);
    retireSetting(id);
}
}
