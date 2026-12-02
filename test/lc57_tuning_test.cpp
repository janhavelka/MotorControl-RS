// SPDX-License-Identifier: MIT
#include "fakes/esp32_uart/Lc57SettingsFixture.h"

namespace {

void tuningRanges() {
    struct TuningRange { Field field; uint16_t reg, minimum, maximum; };
    const TuningRange cases[] = {
        {Field::CURRENT_KP, 9, 50, 5000}, {Field::CURRENT_KI, 10, 1, 500},
        {Field::POSITION_KP, 11, 10, 5000}, {Field::VELOCITY_FEEDFORWARD, 12, 10, 5000},
        {Field::VELOCITY_KP, 13, 10, 5000}, {Field::VELOCITY_KI, 14, 10, 5000},
        {Field::ACCELERATION_FEEDFORWARD, 15, 10, 5000}, {Field::FIR_FILTER, 20, 1, 512},
        {Field::VIBRATION, 26, 0, 1000}, {Field::ARRIVAL_THRESHOLD, 27, 0, 1000}
    };
    for (const auto& test : cases) {
        checkScalarRead(test.field, test.reg, test.minimum, true);
        const auto* info = LC57::nativeSettingInfo(test.field);
        assert(info && info->reg == test.reg && info->maximum == test.maximum && info->unit == LC57::SettingUnit::NATIVE);
        readySettings();
        auto request = settingRequest(test.field, test.minimum);
        request.native.commissioning = true;
        LC57::SettingsContext settings;
        assert(LC57::prepareNativeSetting(settings, request.native, request.facts, 13, hardware.time, hardware.time + 100000));
        request.native.value = test.maximum + 1;
        assert(!LC57::prepareNativeSetting(settings, request.native, request.facts, 14, hardware.time, hardware.time + 100000));
        assert(settings.operationId == 13 && settings.candidate[0] == test.minimum && !hardware.writes);
    }
    checkScalarRead(Field::CURRENT_KI, 0x000A, 1000, false);
}

void tuningParity() {
    for (bool cli : {false, true}) {
        readySettings();
        const auto before = target(2);
        uint32_t id = 0;
        if (cli) {
            command("@4 lc57 settings set acceleration-feedforward 4500 triggers-inhibited 0 0 commissioning prior 120 2");
            contains("accepted");
            id = app->latestOperationId;
        } else {
            auto request = settingRequest(Field::ACCELERATION_FEEDFORWARD, 4500);
            request.native.expectPrevious = true;
            request.native.expectedPrevious = 120;
            assert(!submitLc57Settings(before, request, id) && !hardware.writes && !id);
            request.native.commissioning = true;
            id = submitSetting(request);
        }
        settingInputs();
        readReply(2, 0x000F, 1, {120});
        writeFrame(3, 2, 0x000F, 4500);
        actionReply(hardware.tx);
        readReply(4, 0x000F, 1, {4500});
        const auto result = finishSetting(id);
        assert(result.settings.verified && result.settings.previous[0] == 120);
        assert(result.settings.readback[0] == 4500 && result.coordinateGenerationAfter == before.coordinateGeneration);
        assert(result.configurationGenerationAfter == before.configurationGeneration + 1 && hardware.writes == 5);
        if (!cli) { emitSettingResult(id); retireSetting(id); }
    }

    readySettings(nullptr);
    const auto id = submitSetting(settingRequest(Field::FIR_FILTER, 100));
    settingInputs();
    readReply(2, 0x0014, 1, {80});
    writeFrame(3, 2, 0x0014, 100);
    actionReply(hardware.tx);
    readReply(4, 0x0014, 1, {90});
    const auto mismatch = finishSetting(id);
    assert(mismatch.settings.writeEvidence.execution == ActionExecution::ACKNOWLEDGED);
    assert(mismatch.settings.readbackKnown && !mismatch.settings.verified && mismatch.settings.readback[0] == 90);
    assert(hardware.writes == 5);
}

} // namespace

int main() {
    tuningRanges();
    tuningParity();
}
