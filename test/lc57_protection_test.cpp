// SPDX-License-Identifier: MIT
#include "fakes/esp32_uart/Lc57SettingsFixture.h"

namespace {

void protectionReads() {
    checkScalarRead(Field::HOME_TIMEOUT, 0x16, 0, true);
    checkScalarRead(Field::POWER_ON_HOME, 0x17, 2, false);
    checkScalarRead(Field::FOLLOWING_ERROR, 0x19, 60000, true);
    checkScalarRead(Field::BRAKE_APPLY_DELAY, 0x1C, 3000, true);
    checkScalarRead(Field::BRAKE_RELEASE_DELAY, 0x1D, 3001, false);
    checkScalarRead(Field::CLEAR_ALARM_ON_ENABLE, 0x1E, 1, true);
    checkScalarRead(Field::FAULT_DETECTION, 0x0300, 0x8000, false);
    checkScalarRead(Field::STOP_TIME, 0x2413, 32767, true);
    checkScalarRead(Field::EMERGENCY_STOP_TIME, 0x2414, 0, false);
    checkScalarRead(Field::DEFAULT_ENABLE, 8, 1, true);
    assert(LC57::nativeSettingInfo(Field::HOME_TIMEOUT)->unit == LC57::SettingUnit::MILLISECONDS);
    assert(LC57::nativeSettingInfo(Field::STOP_TIME)->unit == LC57::SettingUnit::MILLISECONDS);
    assert(LC57::nativeSettingInfo(Field::BRAKE_APPLY_DELAY)->unit == LC57::SettingUnit::NATIVE);
}

void protectionParity() {
    for (bool cli : {false, true}) {
        readySettings();
        uint32_t id = 0;
        if (cli) {
            command("@4 lc57 settings set fault-detection 16515 triggers-inhibited 0 0 commissioning 2");
            contains("accepted");
            id = app->latestOperationId;
        } else {
            auto request = settingRequest(Field::FAULT_DETECTION, 0x4083);
            assert(!submitLc57Settings(target(2), request, id) && !hardware.writes);
            request.native.commissioning = true;
            request.native.value = 0;
            assert(!submitLc57Settings(target(2), request, id) && !hardware.writes);
            request.native.value = 0x4087;
            assert(!submitLc57Settings(target(2), request, id) && !hardware.writes);
            request.native.value = 0x4083;
            id = submitSetting(request);
        }
        settingInputs();
        readReply(2, 0x0015, 1, {1});
        readReply(3, 0x0300, 1, {0xE08B});
        writeFrame(4, 2, 0x0300, 0xC083);
        actionReply(hardware.tx);
        readReply(5, 0x0300, 1, {0xC083});
        const auto result = finishSetting(id);
        LC57::NativeSettingObservation observation;
        assert(LC57::getNativeSetting(result.settings, Field::FAULT_DETECTION, observation));
        assert(result.settings.verified && observation.raw == 0xC083 && observation.value == 0x4083);
        assert(hardware.writes == 6);
        if (!cli) { emitSettingResult(id); retireSetting(id); }
    }

    struct TimingField { Field field; uint16_t reg, value; bool commissioning; };
    const TimingField fields[] = {
        {Field::HOME_TIMEOUT, 0x16, 0, false}, {Field::STOP_TIME, 0x2413, 100, false},
        {Field::EMERGENCY_STOP_TIME, 0x2414, 50, false}, {Field::CLEAR_ALARM_ON_ENABLE, 0x1E, 1, true}
    };
    for (const auto& test : fields) {
        readySettings();
        auto request = settingRequest(test.field, test.value);
        request.native.commissioning = test.commissioning;
        const auto id = submitSetting(request);
        settingInputs();
        readReply(2, test.reg, 1, {2});
        writeFrame(3, 2, test.reg, test.value);
        actionReply(hardware.tx);
        readReply(4, test.reg, 1, {test.value});
        assert(finishSetting(id).settings.verified && hardware.writes == 5);
    }
}

void deviationGuards() {
    readySettings("r");
    uint32_t id = 0;
    auto request = settingRequest(Field::FOLLOWING_ERROR, 200);
    request.native.commissioning = true;
    assert(!submitLc57Settings(target(2), request, id) && !hardware.writes);
    request.native.field = Field::DEFAULT_ENABLE; request.native.value = 1;
    assert(!submitLc57Settings(target(2), request, id) && !hardware.writes);
    request.native.field = Field::FAULT_DETECTION;
    id = submitSetting(request);
    settingInputs();
    readReply(2, 0x0015, 1, {0});
    readReply(3, 0x0300, 1, {0x81});
    auto refused = finishSetting(id);
    assert(refused.settings.previousKnown && !refused.settings.verified && hardware.writes == 4);

    readySettings();
    request = settingRequest(Field::FOLLOWING_ERROR, 200);
    request.native.commissioning = true;
    id = submitSetting(request);
    settingInputs();
    readReply(2, 0x0015, 1, {1});
    readReply(3, 0x0019, 1, {100});
    writeFrame(4, 2, 0x0019, 200);
    actionReply(hardware.tx);
    readReply(5, 0x0019, 1, {200});
    assert(finishSetting(id).settings.verified && hardware.writes == 6);
}

void futureHomeAdmission() {
    readySettings();
    uint32_t id = 0;
    auto missing = settingRequest(Field::POWER_ON_HOME, 1);
    missing.native.commissioning = true;
    assert(!submitLc57Settings(target(2), missing, id) && !hardware.writes);
    const auto selected = target(2);
    command("@4 lc57 settings set power-on-home 1 triggers-inhibited 1 0 commissioning future-home 4 1 home-origin DI1 2");
    contains("accepted");
    id = app->latestOperationId;
    readReply(0, 0x001F, 10, {1, 0, 0, 39, 0, 0, 0, 0, 0, 0});
    readReply(1, 0x030B, 1, {0});
    readReply(2, 0x240C, 1, {4});
    readReply(3, 0x0017, 1, {0});
    writeFrame(4, 2, 0x0017, 1);
    actionReply(hardware.tx);
    readReply(5, 0x0017, 1, {1});
    const auto applied = finishSetting(id);
    assert(applied.settings.verified && applied.coordinateGenerationAfter == selected.coordinateGeneration + 1);
    assert(hardware.writes == 6);

    readySettings();
    auto index = settingRequest(Field::POWER_ON_HOME, 1);
    index.native.commissioning = index.native.startupHome.qualified = true;
    index.native.startupHome.method = LC57::HomeMethod::POSITIVE_INDEX;
    assert(!submitLc57Settings(target(2), index, id) && !hardware.writes);
    index.native.startupHome.indexQualified = true;
    id = submitSetting(index);
    settingInputs();
    readReply(2, 0x240C, 1, {17});
    readReply(3, 0x0015, 1, {0});
    assert(!finishSetting(id).settings.previousKnown && hardware.writes == 4);
}

void brakeScope() {
    readySettings();
    auto brake = settingRequest(Field::BRAKE_RELEASE_DELAY, 120);
    brake.native.commissioning = true;
    uint32_t id = 0;
    assert(!submitLc57Settings(target(2), brake, id) && !hardware.writes);
    brake.native.output.terminal = LC57::OutputTerminal::DO2;
    brake.native.output.polarity = LC57::OutputPolarity::NORMALLY_CLOSED;
    brake.native.output.load = LC57::OutputLoad::BRAKE;
    id = submitSetting(brake);
    readReply(0, 0x001F, 10, {0, 2, 0, 0, 0, 0, 0, 0, 0, 0});
    readReply(1, 0x030B, 1, {0});
    readReply(2, 0x0030, 1, {4});
    readReply(3, 0x001D, 1, {50});
    writeFrame(4, 2, 0x001D, 120);
    const auto uncertain = finishSetting(id); // Lost response: never retry or touch the other brake delay.
    assert(uncertain.settings.writeEvidence.execution == ActionExecution::UNKNOWN && hardware.writes == 5);
    assert(!uncertain.settings.readbackKnown && !uncertain.settings.verified);
}

} // namespace

int main() {
    protectionReads();
    protectionParity();
    deviationGuards();
    futureHomeAdmission();
    brakeScope();
}
