// SPDX-License-Identifier: MIT
#include "fakes/esp32_uart/Lc57SettingsFixture.h"

namespace {

void ioChoices() {
    readySettings(nullptr);
    auto input = settingRequest(Field::DI4_FUNCTION, 32);
    input.native.inputWiringQualified = input.native.expectPrevious = true;
    input.facts.inputMask = 8;
    LC57::SettingsContext settings;
    for (uint16_t fn = 0; fn <= 46; ++fn) {
        input.native.value = fn;
        const auto status = LC57::prepareNativeSetting(settings, input.native, input.facts,
            1, hardware.time, hardware.time + 100000);
        assert(bool(status) == ((fn >= 32 && fn <= 42) || fn == 44 || fn == 45));
    }
    auto output = settingRequest(Field::DO2_FUNCTION, 1);
    output.native.expectPrevious = true;
    output.native.output.terminal = LC57::OutputTerminal::DO2;
    for (uint16_t fn = 0; fn <= 20; ++fn) {
        output.native.value = fn;
        output.native.output.load = fn == 4 ? LC57::OutputLoad::BRAKE : LC57::OutputLoad::INDICATOR;
        const auto status = LC57::prepareNativeSetting(settings, output.native, output.facts,
            1, hardware.time, hardware.time + 100000);
        assert(bool(status) == (fn == 1 || fn == 2 || fn == 4 || fn == 8 || (fn >= 16 && fn <= 19)));
    }
    assert(!hardware.writes);

    const Field inputs[] = {Field::DI1_FUNCTION, Field::DI2_FUNCTION, Field::DI3_FUNCTION, Field::DI4_FUNCTION};
    const Field filters[] = {Field::DI1_FILTER, Field::DI2_FILTER, Field::DI3_FILTER, Field::DI4_FILTER};
    for (uint16_t i = 0; i < 4; ++i) {
        checkScalarRead(inputs[i], 0x0022 + 2 * i, 0, false);
        checkScalarRead(filters[i], 0x0021 + 2 * i, 0xFFFF, true);
    }
    checkScalarRead(Field::DO2_FUNCTION, 0x0030, 3, false);
}

void terminalStates() {
    checkScalarRead(Field::DI4_STATE, 0x030B, 0x8018, true);
    checkScalarRead(Field::DO2_STATE, 0x030D, 0x8006, true);
    fresh();
    changeBaud(38400);
    command("@4 lc57 settings read di4-state 2");
    contains("accepted");
    const auto id = app->latestOperationId;
    readReply(0, 0x030B, 1, {0x8010});
    const auto result = finishSetting(id);
    LC57::NativeSettingObservation observation;
    assert(LC57::getNativeSetting(result.settings, Field::DI4_STATE, observation));
    assert(observation.raw == 0x8010 && observation.value == 0 && hardware.writes == 1);
}

void configuredOutput(const uint16_t polarity) {
    readReply(0, 0x001F, 10, {0, polarity, 0, 0, 0, 0, 0, 0, 0, 0});
    readReply(1, 0x030B, 1, {0});
}

Probe::Lc57SettingsCommand digitalOutput() {
    auto request = settingRequest(Field::DO2_LEVEL, 1);
    request.native.output.terminal = LC57::OutputTerminal::DO2;
    request.native.output.polarity = LC57::OutputPolarity::NORMALLY_CLOSED;
    request.native.output.load = LC57::OutputLoad::INDICATOR;
    return request;
}

void ioParity() {
    for (bool cli : {false, true}) {
        readySettings(nullptr);
        uint32_t id = 0;
        if (cli) {
            command("@4 lc57 settings set do2-level 1 triggers-inhibited 0 0 output DO2 nc indicator 2");
            contains("accepted");
            id = app->latestOperationId;
        } else {
            auto request = digitalOutput();
            request.native.output.load = LC57::OutputLoad::UNDECLARED;
            assert(!submitLc57Settings(target(2), request, id) && !hardware.writes);
            request.native.output.load = LC57::OutputLoad::INDICATOR;
            id = submitSetting(request);
        }
        configuredOutput(0x8002);
        readReply(2, 0x0030, 1, {1});
        readReply(3, 0x2400, 1, {0x8011});
        writeFrame(4, 2, 0x2400, 0x8013);
        actionReply(hardware.tx);
        readReply(5, 0x2400, 1, {0x8013});
        const auto result = finishSetting(id);
        LC57::NativeSettingObservation observation;
        assert(LC57::getNativeSetting(result.settings, Field::DO2_LEVEL, observation));
        assert(result.settings.verified && observation.raw == 0x8013 && observation.value == 1 && hardware.writes == 6);
        if (!cli) { emitSettingResult(id); retireSetting(id); }
    }

    readySettings(nullptr);
    command("@4 lc57 settings set di3-polarity 1 triggers-inhibited 4 0 input-wiring prior 32784 2");
    contains("accepted");
    uint32_t id = app->latestOperationId;
    readReply(0, 0x001F, 10, {0x8010, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    readReply(1, 0x030B, 1, {0});
    readReply(2, 0x001F, 1, {0x8010});
    writeFrame(3, 2, 0x001F, 0x8014);
    actionReply(hardware.tx);
    readReply(4, 0x001F, 1, {0x8014});
    auto done = finishSetting(id);
    assert(done.settings.verified && done.settings.readback[0] == 0x8014 && hardware.writes == 5);

    readySettings(nullptr);
    command("@4 lc57 settings set di4-function 45 triggers-inhibited 8 0 input-wiring prior 0 2");
    contains("accepted");
    id = app->latestOperationId;
    settingInputs();
    readReply(2, 0x0028, 1, {0});
    writeFrame(3, 2, 0x0028, 45);
    actionReply(hardware.tx);
    readReply(4, 0x0028, 1, {45});
    assert(finishSetting(id).settings.verified && hardware.writes == 5);

    readySettings(nullptr);
    command("@4 lc57 settings set do1-polarity 1 triggers-inhibited 0 0 output DO1 no indicator prior 32770 2");
    contains("accepted");
    id = app->latestOperationId;
    configuredOutput(0x8002);
    readReply(2, 0x0020, 1, {0x8002});
    writeFrame(3, 2, 0x0020, 0x8003);
    actionReply(hardware.tx);
    readReply(4, 0x0020, 1, {0x8003});
    assert(finishSetting(id).settings.verified && hardware.writes == 5);
}

void refusedAndUnknown() {
    readySettings(nullptr);
    auto id = submitSetting(digitalOutput());
    configuredOutput(2);
    readReply(2, 0x0030, 1, {8});
    assert(!finishSetting(id).settings.previousKnown && hardware.writes == 3);

    readySettings(nullptr);
    id = submitSetting(digitalOutput());
    readReply(0, 0x001F, 10, {0, 1, 0, 0, 0, 0, 0, 0, 0, 0});
    assert(!finishSetting(id).settings.previousKnown && hardware.writes == 1);

    readySettings(nullptr);
    id = submitSetting(digitalOutput());
    configuredOutput(2);
    readReply(2, 0x0030, 1, {1});
    readReply(3, 0x2400, 1, {0x8001});
    writeFrame(4, 2, 0x2400, 0x8003);
    const auto result = finishSetting(id);
    assert(result.settings.writeEvidence.execution == ActionExecution::UNKNOWN && result.settings.previous[0] == 0x8001);
    assert(result.settings.candidate[0] == 0x8003 && !result.settings.readbackKnown && hardware.writes == 5);
}

} // namespace

int main() {
    ioChoices();
    terminalStates();
    ioParity();
    refusedAndUnknown();
}
