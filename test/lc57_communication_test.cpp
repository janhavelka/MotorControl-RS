// SPDX-License-Identifier: MIT
#include "fakes/esp32_uart/Lc57SettingsFixture.h"

namespace {

Probe::Lc57SettingsCommand addressRequest() {
    auto request = settingRequest(Field::STORED_ADDRESS, 0);
    request.kind = Probe::Lc57SettingsKind::ADDRESS;
    request.addressChange.requested = lc57ActionBinding(target(7));
    request.addressChange.softwareDip = request.addressChange.endpointReserved = request.addressChange.routeBackQualified = true;
    request.addressChange.checkDelayUs = 30000;
    request.addressBudgetUs = 600000;
    return request;
}

void addressParity() {
    for (bool cli : {false, true}) {
        readySettings();
        const auto old = target(2), requested = target(7);
        uint32_t id = 0;
        if (cli) {
            command("@4 lc57 settings address 7 38400 30 600 software-dip endpoint-vacant route-back triggers-inhibited 0 0 2");
            contains("accepted");
            id = app->latestOperationId;
        } else id = submitSetting(addressRequest());
        assert(app->owner.commissioningOwned());
        settingInputs();
        readReply(2, 0x0036, 1, {2});
        writeFrame(3, 2, 0x0036, 7);
        const uint64_t writeUs = hardware.writeStarted;
        actionReply(hardware.tx);
        waitReadTx(4);
        assert(hardware.writeStarted >= writeUs + 30000);
        assert(hardware.tx == frame({7, 3, 0, 0x36, 0, 1}));
        actionReply(frame({7, 3, 2, 0, 7}));
        auto result = finishSetting(id);
        assert(result.settings.verified && result.settings.readbackEvidence.raw[0] == 7);
        LC57::NativeSettingObservation observation;
        assert(LC57::getNativeSetting(result.settings, Field::STORED_ADDRESS, observation));
        assert(observation.raw == 7 && LC57::sameReadBinding(observation.binding.read, lc57ReadBinding(requested)));
        assert(observation.binding.coordinateGeneration == requested.coordinateGeneration);
        assert(result.settings.writeEvidence.execution == ActionExecution::ACKNOWLEDGED);
        assert(result.settings.readbackEvidence.earliestUs >= result.settings.readbackEligibleUs);
        assert(result.settings.readbackEvidence.latestUs <= result.settings.deadlineUs);
        assert(hardware.writes == 5 && !app->owner.commissioningOwned());
        assert(target(2).serialGeneration == old.serialGeneration && target(7).tuple.baud == requested.tuple.baud);
        assert(target(2).configurationGeneration == old.configurationGeneration + 1);
        assert(target(7).coordinateGeneration == requested.coordinateGeneration + 1);
        command("@5 result " + std::to_string(id));
        contains("\"activation_observed\":true");
        if (!cli && std::getenv("MOTORCONTROLRS_LC57_STAGE10_OUTPUT")) std::fputs(Serial.output.c_str(), stdout);
        assert(copyLc57SettingsResult(id, result) && !result.stale);
        ++app->lc57Generations[7];
        assert(copyLc57SettingsResult(id, result) && result.stale && result.settings.verified);
    }
}

void addressGuards() {
    readySettings();
    auto request = addressRequest();
    uint32_t id = 0;
    auto invalid = request;
    invalid.addressChange.requested.read.activeSerial.baud = 19200;
    assert(!submitLc57Settings(target(2), invalid, id));
    invalid = request;
    invalid.addressChange.requested.read.configurationGeneration++;
    assert(!submitLc57Settings(target(2), invalid, id));
    invalid = request;
    invalid.addressChange.softwareDip = false;
    assert(!submitLc57Settings(target(2), invalid, id));
    invalid = request;
    invalid.addressChange.endpointReserved = false;
    assert(!submitLc57Settings(target(2), invalid, id));
    invalid = request;
    invalid.addressChange.requested.read.target.address = 248;
    assert(!submitLc57Settings(target(2), invalid, id));
    invalid = request;
    invalid.addressBudgetUs = request.addressChange.checkDelayUs;
    assert(!submitLc57Settings(target(2), invalid, id));
    assert(!id && !hardware.writes);
    id = submitSetting(request);
    auto other = settingRequest(Field::STORED_ADDRESS, 0);
    other.native.readOnly = true;
    other.facts.binding = lc57ActionBinding(target(7));
    uint32_t displaced = 0;
    assert(!submitLc57Settings(target(7), other, displaced) && !displaced);
    settingInputs();
    readReply(2, 0x0036, 1, {7});
    const auto result = finishSetting(id);
    assert(result.settings.previousKnown && result.settings.previous[0] == 7 && !result.settings.verified);
    assert(hardware.writes == 3 && !app->owner.commissioningOwned());
    checkScalarRead(Field::STORED_ADDRESS, 0x0036, 255, true);
}

void addressTiming() {
    readySettings();
    const auto request = addressRequest();
    const auto now = hardware.time;
    LC57::SettingsContext settings;
    assert(LC57::prepareAddressChange(settings, request.addressChange, request.facts, 57, now, now + 100000));
    const auto operationDeadline = settings.deadlineUs, writeDeadline = settings.writeDeadlineUs;
    const auto reply = [&](const std::vector<uint8_t>& bytes, uint64_t stamp) {
        LC57::PreparedSettings work;
        assert(LC57::nextSettings(settings, stamp, work));
        LC57::ActionResponse event;
        event.configurationGeneration = work.binding.read.configurationGeneration;
        event.coordinateGeneration = work.binding.coordinateGeneration;
        event.wire.txComplete = event.wire.responseConfirmed = true;
        auto& wire = event.wire.transport;
        wire.kind = ReadEventKind::FRAME;
        wire.target = work.binding.read.target;
        wire.operationId = work.operationId;
        wire.step = work.step;
        wire.frame = bytes.data();
        wire.length = bytes.size();
        wire.txAccepted = work.length;
        wire.qualified = true;
        wire.earliestUs = wire.latestUs = stamp;
        assert(LC57::advanceSettings(settings, event, stamp));
    };
    auto inputs = std::vector<uint8_t>(23, 0);
    inputs[0] = 2; inputs[1] = 3; inputs[2] = 20;
    reply(frame(inputs), now + 1000);
    reply(frame({2, 3, 2, 0, 0}), now + 2000);
    reply(frame({2, 3, 2, 0, 2}), now + 3000);
    reply(frame({2, 6, 0, 0x36, 0, 7}), now + 4000);
    LC57::PreparedSettings work;
    assert(settings.readbackEligibleUs == now + 34000 && settings.deadlineUs == operationDeadline && settings.writeDeadlineUs == writeDeadline);
    assert(!LC57::nextSettings(settings, settings.readbackEligibleUs - 1, work));
    assert(LC57::nextSettings(settings, settings.readbackEligibleUs, work) && work.binding.read.target.address == 7);
    LC57::ActionResponse late;
    const auto raw = frame({7, 3, 2, 0, 7});
    late.configurationGeneration = work.binding.read.configurationGeneration;
    late.coordinateGeneration = work.binding.coordinateGeneration;
    late.wire.txComplete = late.wire.responseConfirmed = true;
    auto& wire = late.wire.transport;
    wire.kind = ReadEventKind::FRAME;
    wire.frame = raw.data(); wire.length = raw.size(); wire.txAccepted = 8; wire.qualified = true;
    wire.target = work.binding.read.target; wire.operationId = work.operationId; wire.step = work.step;
    wire.earliestUs = wire.latestUs = settings.readbackEligibleUs - 1;
    assert(!LC57::advanceSettings(settings, late, wire.latestUs) && !settings.readbackKnown);
    wire.earliestUs = wire.latestUs = operationDeadline + 1;
    assert(LC57::advanceSettings(settings, late, wire.latestUs));
    assert(settings.outcome == ActionOutcome::DEADLINE && !settings.readbackKnown);
    assert(settings.writeEvidence.execution == ActionExecution::ACKNOWLEDGED && !LC57::nextSettings(settings, wire.latestUs, work));
}

void unknownActivation() {
    for (bool lostWrite : {false, true}) {
        readySettings();
        const auto id = submitSetting(addressRequest());
        settingInputs();
        readReply(2, 0x0036, 1, {2});
        writeFrame(3, 2, 0x0036, 7);
        if (!lostWrite) {
            actionReply(hardware.tx);
            waitReadTx(4);
            assert(hardware.tx[0] == 7);
            // An old endpoint's response cannot complete a check at the new route.
            actionReply(frame({2, 3, 2, 0, 7}));
        }
        const auto result = finishSetting(id);
        assert(result.settings.writeEvidence.execution == (lostWrite ? ActionExecution::UNKNOWN : ActionExecution::ACKNOWLEDGED));
        assert(!result.settings.readbackKnown && !result.settings.verified);
        assert(hardware.writes == (lostWrite ? 4u : 5u));
        command("@5 result " + std::to_string(id));
        contains("\"activation_unknown\":true");
    }
}

} // namespace

int main() {
    addressParity();
    addressGuards();
    addressTiming();
    unknownActivation();
}
