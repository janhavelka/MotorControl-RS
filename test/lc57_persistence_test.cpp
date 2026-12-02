// SPDX-License-Identifier: MIT
#include "fakes/esp32_uart/Lc57SettingsFixture.h"

namespace {

Probe::Lc57SettingsCommand persistenceRequest(bool restore = false) {
    auto request = settingRequest(Field::STORED_ADDRESS, 0);
    request.kind = Probe::Lc57SettingsKind::PERSISTENCE;
    request.persistence.effectsQualified = true;
    if (restore) {
        request.persistence.kind = LC57::PersistenceKind::FACTORY_RESTORE;
        request.persistence.isolated = request.persistence.restartControlled = request.persistence.routeBackQualified = true;
        request.persistence.backupSource = UINT32_MAX;
    }
    return request;
}

void persistenceParity() {
    for (bool restore : {false, true}) for (bool cli : {false, true}) {
        readySettings();
        const auto before = target(2);
        const auto other = target(5);
        const uint16_t reg = restore ? 0x03F1 : 0x03F0;
        uint32_t id = 0;
        if (cli) {
            command(restore ? "@4294967295 lc57 settings factory-restore effects-qualified isolated restart-controlled route-back backup 4294967295 triggers-inhibited 0 0 2" :
                              "@4 lc57 settings save effects-qualified triggers-inhibited 0 0 2");
            contains("accepted");
            id = app->latestOperationId;
        } else id = submitSetting(persistenceRequest(restore));
        assert(app->owner.commissioningOwned());
        settingInputs();
        readReply(2, 0x0036, 1, {55});
        writeFrame(3, 2, reg, 1);
        actionReply(hardware.tx);
        const auto result = finishSetting(id);
        assert(result.settings.outcome == ActionOutcome::ACKNOWLEDGED && !result.settings.readbackKnown && !result.settings.verified);
        assert(result.settings.writeEvidence.execution == ActionExecution::ACKNOWLEDGED);
        assert(result.settings.priorRegister == 0x0036 && result.settings.previousKnown && result.settings.previous[0] == 55);
        assert(result.backupSource == (restore ? UINT32_MAX : 0u));
        assert(target(2).configurationGeneration == before.configurationGeneration + 1);
        assert(target(2).coordinateGeneration == before.coordinateGeneration + (restore ? 1u : 0u));
        assert(target(5).configurationGeneration == other.configurationGeneration + (restore ? 1u : 0u));
        // Firmware may self-clear later. There is no trigger read, reset, replay or follow-up write.
        advanceHardware(hardware.time + 1000000);
        for (unsigned i = 0; i < 50; ++i) step();
        assert(hardware.writes == 4 && !app->owner.commissioningOwned());
        command("@5 result " + std::to_string(id));
        contains("\"durability\":\"unverified\"");
        contains(restore ? "\"settings_kind\":\"factory_restore\"" : "\"settings_kind\":\"save\"");
        if (restore && !cli && std::getenv("MOTORCONTROLRS_LC57_STAGE10_OUTPUT")) std::fputs(Serial.output.c_str(), stdout);
    }
}

void persistenceAdmission() {
    readySettings();
    auto request = persistenceRequest(true);
    uint32_t id = 0;
    auto invalid = request;
    invalid.persistence.backupSource = 0;
    assert(!submitLc57Settings(target(2), invalid, id));
    invalid = request;
    invalid.persistence.restartControlled = false;
    assert(!submitLc57Settings(target(2), invalid, id));
    invalid = request;
    invalid.facts.inputTriggerInhibited = false;
    assert(!submitLc57Settings(target(2), invalid, id));
    invalid = request;
    invalid.facts.binding.read.configurationGeneration++;
    assert(!submitLc57Settings(target(2), invalid, id));
    assert(!id && !hardware.writes && !app->owner.commissioningOwned());
    id = submitSetting(request);
    uint32_t competing = 0;
    assert(!submitLc57Settings(target(2), request, competing) && !competing);
    assert(cancelLc57Settings(id));
    const auto cancelled = finishSetting(id);
    assert(cancelled.settings.outcome == ActionOutcome::CANCELLED && hardware.writes <= 1);
    assert(cancelled.settings.writeEvidence.execution == ActionExecution::NOT_TRANSMITTED);
}

void persistenceFrames() {
    readySettings();
    for (bool restore : {false, true}) {
        auto request = persistenceRequest(restore);
        request.facts.binding.read.target.address = request.facts.binding.read.target.id = 1;
        request.facts.qualification.binding = request.facts.binding.read;
        const auto now = hardware.time;
        LC57::PersistenceContext context;
        assert(LC57::preparePersistence(context, request.persistence, request.facts, 91, now, now + 250000));
        uint8_t bytes[8];
        const auto& settings = context.sequence;
        assert(LC57::buildWriteSingleRegister(1, settings.reg, settings.candidate[0], settings.singleWrite, bytes, sizeof(bytes)) == 8);
        const uint8_t save[] = {1, 6, 3, 0xF0, 0, 1, 0x48, 0x7D};
        const uint8_t reset[] = {1, 6, 3, 0xF1, 0, 1, 0x19, 0xBD};
        assert(std::memcmp(bytes, restore ? reset : save, 8) == 0);
    }
}

void restorePartialEvidence() {
    for (bool rejected : {false, true}) {
        readySettings();
        const auto before = target(2);
        auto request = persistenceRequest(true);
        const auto id = submitSetting(request);
        settingInputs();
        readReply(2, 0x0036, 1, {2});
        writeFrame(3, 2, 0x03F1, 1);
        if (rejected) actionReply(frame({2, 0x86, 3}));
        const auto result = finishSetting(id);
        assert(result.settings.previousKnown && !result.settings.verified && !result.settings.readbackKnown);
        assert(result.settings.writeEvidence.execution == (rejected ? ActionExecution::REJECTED : ActionExecution::UNKNOWN));
        assert(result.settings.writeEvidence.status.detail == (rejected ? 3 : 0));
        assert(target(2).coordinateGeneration == before.coordinateGeneration + (rejected ? 0u : 1u));
        assert(hardware.writes == 4);
    }
}

} // namespace

int main() {
    persistenceParity();
    persistenceAdmission();
    persistenceFrames();
    restorePartialEvidence();
}
