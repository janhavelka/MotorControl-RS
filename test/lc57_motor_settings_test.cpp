// SPDX-License-Identifier: MIT
#include "fakes/esp32_uart/Lc57SettingsFixture.h"

namespace {

void motorDescriptors() {
    struct FieldRange { Field field; uint16_t reg, minimum, maximum; bool affectsCoordinates; };
    const FieldRange cases[] = {
        {Field::HALF_CURRENT_TIME, 2, 0, 15000, false}, {Field::HALF_CURRENT_RATIO, 3, 0, 100, false},
        {Field::MOTOR_IDENTIFICATION, 6, 0, 1, false}, {Field::DIRECTION_LEVEL, 7, 0, 1, true},
        {Field::SUBDIVISION, 0x10, 200, 60000, true}, {Field::OPEN_CURRENT, 0x11, 1000, 6000, false},
        {Field::CLOSED_CURRENT, 0x12, 1000, 6000, false}, {Field::ENCODER_LINES, 0x13, 1000, 30000, true},
        {Field::LOOP_MODE, 0x15, 0, 1, true},
    };
    for (const auto& test : cases) {
        checkScalarRead(test.field, test.reg, test.minimum, true);
        const auto* info = LC57::nativeSettingInfo(test.field);
        assert(info && info->reg == test.reg && info->maximum == test.maximum && info->coordinateAffecting == test.affectsCoordinates);
        readySettings();
        auto request = settingRequest(test.field, test.maximum);
        request.native.commissioning = request.native.encoderCalibrated = true;
        LC57::SettingsContext settings;
        assert(LC57::prepareNativeSetting(settings, request.native, request.facts, 13, hardware.time, hardware.time + 100000));
        request.native.value = static_cast<uint16_t>(test.maximum + 1);
        assert(!LC57::prepareNativeSetting(settings, request.native, request.facts, 14, hardware.time, hardware.time + 100000));
        assert(settings.operationId == 13 && settings.candidate[0] == test.maximum && hardware.writes == 0);
    }
    checkScalarRead(Field::DIRECTION_LEVEL, 7, 0x1234, false);
    assert(!LC57::nativeSettingInfo(static_cast<Field>(255)));
}

void motorSettingParity() {
    for (bool cli : {false, true}) {
        readySettings();
        const auto binding = target(2);
        uint32_t id = 0;
        if (cli) {
            command("@4 lc57 settings set encoder-lines 4096 triggers-inhibited 0 0 commissioning encoder-calibrated prior 1000 2");
            contains("accepted");
            id = app->latestOperationId;
        } else {
            auto request = settingRequest(Field::ENCODER_LINES, 4096);
            request.native.commissioning = true;
            request.native.expectPrevious = true;
            request.native.expectedPrevious = 1000;
            assert(!submitLc57Settings(binding, request, id) && !id && !hardware.writes);
            request.native.encoderCalibrated = true;
            id = submitSetting(request);
        }
        settingInputs();
        readReply(2, 0x0013, 1, {1000});
        writeFrame(3, 2, 0x0013, 4096);
        actionReply(hardware.tx);
        readReply(4, 0x0013, 1, {4096});
        const auto result = finishSetting(id);
        LC57::NativeSettingObservation observed;
        assert(LC57::getNativeSetting(result.settings, Field::ENCODER_LINES, observed) && observed.valueKnown && observed.raw == 4096);
        assert(result.coordinateGenerationAfter == binding.coordinateGeneration + 1 &&
               result.configurationGenerationAfter == binding.configurationGeneration + 1 && hardware.writes == 5);
        LC57::HomePrerequisites home;
        assert(!result.stale && !inspectLc57HomePrerequisites(binding, home));
        if (!cli) { emitSettingResult(id); retireSetting(id); }
    }

    fresh();
    changeBaud(38400);
    command("@4 lc57 settings read direction-level 2");
    contains("accepted");
    const auto id = app->latestOperationId;
    readReply(0, 7, 1, {256});
    const auto result = finishSetting(id);
    assert(result.settings.readback[0] == 256 && hardware.writes == 1);
}

void commissioningGuards() {
    readySettings("r");
    const auto binding = target(2);
    auto request = settingRequest(Field::CLOSED_CURRENT, 3000);
    uint32_t id = 0;
    assert(!submitLc57Settings(binding, request, id) && !hardware.writes);
    request.native.commissioning = true;
    assert(!submitLc57Settings(binding, request, id) && !hardware.writes);
    request.native.field = Field::LOOP_MODE; request.native.value = 1; request.native.encoderCalibrated = true;
    assert(!submitLc57Settings(binding, request, id) && !hardware.writes);

    request = settingRequest(Field::OPEN_CURRENT, 2450);
    assert(!submitLc57Settings(binding, request, id) && !hardware.writes);
    request.native.commissioning = true;
    id = submitSetting(request);
    settingInputs();
    readReply(2, 0x0015, 1, {1});
    auto refused = finishSetting(id);
    assert(!refused.settings.verified && !refused.settings.previousKnown && hardware.writes == 3);

    readySettings();
    request = settingRequest(Field::CLOSED_CURRENT, 3200);
    request.native.commissioning = true;
    id = submitSetting(request);
    settingInputs();
    readReply(2, 0x0015, 1, {1});
    readReply(3, 0x0012, 1, {3000});
    writeFrame(4, 2, 0x0012, 3200);
    actionReply(hardware.tx);
    readReply(5, 0x0012, 1, {3200});
    assert(finishSetting(id).settings.verified && hardware.writes == 6);
}

void coordinateUncertainty() {
    readySettings();
    auto old = target(2);
    auto observed = settingRequest(Field::SUBDIVISION, 0);
    observed.native.readOnly = true;
    const auto read = submitSetting(observed);
    readReply(0, 0x0010, 1, {1000});
    assert(!finishSetting(read).stale);

    auto changed = settingRequest(Field::SUBDIVISION, 2000);
    changed.native.commissioning = true;
    const auto update = submitSetting(changed);
    readReply(1, 0x001F, 10, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    readReply(2, 0x030B, 1, {0});
    readReply(3, 0x0010, 1, {1000});
    writeFrame(4, 2, 0x0010, 2000); // No reply can prove which value is now stored.
    const auto uncertain = finishSetting(update);
    assert(uncertain.settings.writeEvidence.execution == ActionExecution::UNKNOWN && !uncertain.settings.readbackKnown);
    assert(hardware.writes == 5 && uncertain.coordinateGenerationAfter == old.coordinateGeneration + 1);
    assert(uncertain.configurationGenerationAfter == old.configurationGeneration + 1 && finishSetting(read).stale);
    LC57::MovePrerequisites facts;
    assert(!inspectLc57PositionPrerequisites(old, facts));
}

} // namespace

int main() {
    motorDescriptors();
    motorSettingParity();
    commissioningGuards();
    coordinateUncertainty();
}
