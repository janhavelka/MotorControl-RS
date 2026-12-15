// SPDX-License-Identifier: MIT
// Actual application and console paths; supplied SDK evidence is simulated.
#include "../examples/probe_cli/ProbeApp.cpp"
#include "fakes/esp32_uart/UsbConsoleFixture.h"
#include "../examples/probe_cli/ArduinoPlatform.cpp"
#include "../examples/probe_cli/main.cpp"
#include "TestCrc.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
namespace {
using namespace MotorControlRS;
// Every frame the fake UART transmitted since fresh(), captured after each
// service pass; txGaps counts passes that wrote more than one frame (a frame
// the log could not see).
std::vector<std::vector<uint8_t>> txLog;
unsigned txLogged = 0, txGaps = 0;
void captureTx() {
    if (hardware.writes == txLogged) return;
    if (hardware.writes != txLogged + 1) ++txGaps;
    txLog.push_back(hardware.tx); txLogged = hardware.writes;
}
void fresh() {
    txLog.clear(); txLogged = txGaps = 0;
    if (app) { app->~App(); std::free(app); app = nullptr; }
    uart.~Esp32S3Uart(); new (&uart) Esp32S3Uart;
    resetHardware(); resetUsbConsole(); platformReady = writeResponseConfirmed = false;
    assert(beginApplication({Board::kRs485TxPin, Board::kRs485RxPin, Board::kRs485DeRePin,
        Board::kRs485DeReActiveHigh}, false)); // Explicit alternate/unknown-echo topology.
    assert(app && !hardware.writes && !writeResponseConfirmed);
    hardware.txCharacterUs = 87; assert(uart.startCapture(20, timing().holdUs));
}
void step() { advanceHardware(hardware.time + 10); loop(); captureTx(); }
Probe::ResultView view(uint32_t id) {
    Probe::ResultView v; assert(host(app).result(app, id, v)); return v;
}
std::vector<uint8_t> words(const std::vector<uint16_t>& values, uint8_t address = 1) {
    std::vector<uint8_t> bytes = {address, 3, static_cast<uint8_t>(values.size() * 2)};
    for (auto value : values) { bytes.push_back(static_cast<uint8_t>(value >> 8)); bytes.push_back(static_cast<uint8_t>(value)); }
    TestCrc::appendCrc(bytes); return bytes;
}
void waitTx(uint32_t id) {
    for (unsigned i = 0; i < 25000 && !app->owner.txAccepted(findRecord(*app, id)->requestId); ++i) step();
    assert(app->owner.txAccepted(findRecord(*app, id)->requestId));
}
void reply(uint32_t id, const std::vector<uint8_t>& supplied) {
    const bool typed = view(id).typedRead != nullptr;
    const auto token = typed ? view(id).typedRead->step : view(id).driverContext->step;
    waitTx(id);
    scheduleReply(std::max(hardware.writeStarted + 8 * 87 + 1000, hardware.time + 1000), supplied.empty() ? hardware.tx : supplied);
    for (unsigned i = 0; i < 25000 && view(id).pending &&
         (typed ? view(id).typedRead->step : view(id).driverContext->step) == token; ++i) step();
    assert(!view(id).pending || (typed ? view(id).typedRead->step : view(id).driverContext->step) != token);
}
uint32_t read(ESS::DriverGroup group, const std::vector<uint16_t>& raw, uint8_t address = 1) {
    ESS::DriverRequest request; request.group = group;
    uint32_t id = 0;
    assert(host(app).startDriver(app, 1, address, ESS::DriverKind::READ, request, id) == Probe::Action::OK);
    for (std::size_t offset = 0; offset < raw.size(); offset += 4)
        reply(id, words(std::vector<uint16_t>(raw.begin() + offset, raw.begin() + std::min(raw.size(), offset + 4)), address));
    assert(view(id).driverContext->outcome == ESS::DriverOutcome::SUCCESS);
    return id;
}
void identity() {
    uint32_t id = 0;
    assert(host(app).startTypedRead(app, 2, 1, ESS::ReadKind::IDENTITY, id) == Probe::Action::OK);
    reply(id, words({0x4EEA, 0x29, 1, 0})); assert(app->identity.operationId == id);
}
void ioBaseline() {
    ESS::DriverRequest request; request.group = ESS::DriverGroup::IO;
    uint32_t id = 0;
    const auto started = host(app).startDriver(app, 3, 1, ESS::DriverKind::READ, request, id);
    if (started != Probe::Action::OK) std::fprintf(stderr, "ioBaseline start %d\n", static_cast<int>(started));
    assert(started == Probe::Action::OK);
    reply(id, words({0, 1, 2, 3, 0})); reply(id, words({0, 0, 0})); reply(id, words({0}));
    assert(view(id).driverContext->outcome == ESS::DriverOutcome::SUCCESS);
}
void stationary() {
    for (auto kind : {ESS::StateBlock::MOTION, ESS::StateBlock::IO}) {
        auto& block = app->stateCache.blocks[static_cast<uint8_t>(kind)];
        block.valid = true; block.value.target = app->axis.target; block.value.rawMotion = 1;
        block.observedEarliestUs = block.observedLatestUs = hardware.time; block.invalidatedUs = 0;
    }
    app->knownTargets[0] |= 2;
}
ESS::DriverRequest filter(uint16_t value = 3) {
    ESS::DriverRequest request;
    assert(ESS::prepareTuningValue(request, ESS::TuningParameter::INPUT_FILTER, value));
    request.configurationGeneration = app->axis.generation; return request;
}
void baseline() {
    fresh(); read(ESS::DriverGroup::FILTERS, {2, 5, 4000, 5, 10, 512}); identity(); ioBaseline(); stationary();
}
void readsAndChangedCompletion() {
    fresh(); const auto old = read(ESS::DriverGroup::FILTERS, {2, 5, 4000, 5, 10, 512});
    app->axis.units.commandStepsPerMotorTurn = UnitScale(1000, 1, ScaleSource::QUALIFIED);
    app->axis.originKnown = true; app->movePrerequisites.readinessQualified = true;
    const auto generation = app->axis.generation;
    read(ESS::DriverGroup::CURRENT_LOOP, {4096, 1024, 28, 1228});
    assert(app->axis.generation == generation && app->axis.originKnown);
    read(ESS::DriverGroup::FILTERS, {2, 5, 4000, 6, 10, 512});
    assert(app->axis.generation > generation && !app->axis.originKnown && !app->movePrerequisites.readinessQualified);
    assert(app->axis.units.commandStepsPerMotorTurn.numerator == 1000 && app->commandPolarityKnown);
    assert(view(old).driverContext->configurationGeneration == generation && view(old).driverContext->observations[0].raw[10] == 5);
    const auto stable = app->axis.generation;
    read(ESS::DriverGroup::CURRENT_LOOP, {4096, 1024, 28, 1228});
    read(ESS::DriverGroup::LA, {10, 32, 320, 15, 33, 320, 20, 35});
    read(ESS::DriverGroup::COLLISION, {200, 50});
    assert(app->axis.generation == stable); // Different group baselines cannot be compared as geometry.
    const auto cached = tuningCache(*app, ESS::DriverGroup::COLLISION);
    read(ESS::DriverGroup::COLLISION, {201, 51}, 2);
    assert(tuningCache(*app, ESS::DriverGroup::COLLISION).operationId == cached.operationId &&
           tuningCache(*app, ESS::DriverGroup::COLLISION).raw[0] == 200);
    assert(hardware.writes == 10); // Only the bounded read windows above.
}
void safeFilterAndGuards() {
    baseline(); const auto writes = hardware.writes;
    ESS::DriverRequest request;
    assert(ESS::prepareTuningValue(request, ESS::TuningParameter::CURRENT_LOOP_KP, 1024));
    uint32_t untouched = 99;
    assert(host(app).startDriver(app, 4, 1, ESS::DriverKind::UPDATE, request, untouched) != Probe::Action::OK);
    app->inputWiring[0] = InputWiring::UNKNOWN; request = filter();
    // Unknown wiring leaves the passive path; the experiment then needs CONFIGURE facts.
    assert(host(app).startDriver(app, 4, 1, ESS::DriverKind::UPDATE, request, untouched) == Probe::Action::QUALIFICATION_REQUIRED);
    Probe::SettingsRefusal refusal;
    assert(copySettingsRefusal(refusal) && !std::strcmp(refusal.reason, "input_facts_required") && !std::strcmp(refusal.purpose, "configure"));
    assert(untouched == 99 && hardware.writes == writes);
    app->inputWiring[0] = InputWiring::UNCONNECTED;
    app->axis.units.commandStepsPerMotorTurn = UnitScale(1000, 1, ScaleSource::QUALIFIED);
    const auto generation = app->axis.generation;
    Serial.input = "@5 tuning filters set input-filter 3\n";
    for (unsigned i = 0; i < 100 && !Serial.input.empty(); ++i) step();
    const auto id = app->latestOperationId; waitTx(id);
    assert(app->axis.generation > generation && !tuningCache(*app, ESS::DriverGroup::FILTERS).operationId && axisReserved(*app, 1));
    assert(app->axis.units.commandStepsPerMotorTurn.numerator == 1000 && app->commandPolarityKnown);
    reply(id, {}); reply(id, words({3}));
    const auto& context = *view(id).driverContext;
    assert(context.outcome == ESS::DriverOutcome::SUCCESS && !context.uncertain);
    assert(!context.progress[0].acknowledged && context.progress[0].execution == ActionExecution::UNKNOWN && context.progress[0].readbackKnown);
    for (unsigned i = 0; i < 100; ++i) step();
    assert(Serial.output.find("\"type\":\"tuning\"") != std::string::npos && hardware.writes == writes + 2);
}
// The passive path needs every fact; without it, an asserted input or an
// unconfirmed I/O settings step is an unnamed core refusal, and no frame is sent.
void passiveTuningInputs() {
    baseline(); const auto writes = hardware.writes;
    auto& io = app->stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::IO)];
    Probe::SettingsRefusal refusal; uint32_t untouched = 99;
    auto request = filter();
    io.value.rawInputs = 1;
    assert(host(app).startDriver(app, 4, 1, ESS::DriverKind::UPDATE, request, untouched) == Probe::Action::INVALID);
    assert(!copySettingsRefusal(refusal) && untouched == 99);
    io.value.rawInputs = 0; app->ioSettings.provenance[1].responseConfirmed = false;
    assert(host(app).startDriver(app, 4, 1, ESS::DriverKind::UPDATE, request, untouched) == Probe::Action::INVALID);
    assert(!copySettingsRefusal(refusal) && untouched == 99 && hardware.writes == writes);
    app->ioSettings.provenance[1].responseConfirmed = true;
    // The admitted window spans the I/O settings read and the later input-level sample.
    assert(app->ioSettings.provenance[0].attemptedUs < io.observedEarliestUs);
    uint32_t id = 0;
    assert(host(app).startDriver(app, 4, 1, ESS::DriverKind::UPDATE, request, id) == Probe::Action::OK);
    const auto& p = findRecord(*app, id)->driver.prerequisites;
    assert(p.tuningEffectsQualifiedFields == request.fields && p.tuningEarliestUs == app->ioSettings.provenance[0].attemptedUs &&
           p.tuningLatestUs == io.observedLatestUs);
}
void failuresAndRecovery() {
    baseline(); auto request = filter(); uint32_t id = 0;
    assert(host(app).startDriver(app, 6, 1, ESS::DriverKind::UPDATE, request, id) == Probe::Action::OK);
    reply(id, {}); reply(id, words({2}));
    assert(view(id).driverContext->outcome == ESS::DriverOutcome::READBACK_MISMATCH && view(id).driverContext->uncertain);
    const auto writes = hardware.writes;
    for (unsigned i = 0; i < 100; ++i) step();
    assert(hardware.writes == writes);
    baseline(); request = filter();
    assert(host(app).startDriver(app, 7, 1, ESS::DriverKind::UPDATE, request, id) == Probe::Action::OK); waitTx(id);
    const auto acceptedWrites = hardware.writes;
    Serial.input = "@8 recover\n";
    for (unsigned i = 0; i < 100 && !Serial.input.empty(); ++i) step();
    for (unsigned i = 0; i < 80000 && (app->owner.recovering() || view(id).pending); ++i) step();
    assert(view(id).driverContext->outcome == ESS::DriverOutcome::CANCELLED && view(id).driverContext->uncertain);
    assert(view(id).driverContext->effects == 1 && !view(id).driverContext->progress[0].readbackKnown);
    assert(hardware.writes == acceptedWrites && !axisReserved(*app, 1));
}
ESS::DriverRequest threshold(uint16_t value) {
    ESS::DriverRequest request;
    assert(ESS::prepareTuningValue(request, ESS::TuningParameter::POSITION_ERROR_ALARM_THRESHOLD, value));
    request.configurationGeneration = app->axis.generation; return request;
}
void alarmThresholdExperiment() {
    // The deviation-threshold row (wired bench 15, D12): 1..4000 alone, from any stored value.
    baseline(); const auto writes = hardware.writes; uint32_t id = 99;
    auto request = threshold(4001);
    assert(host(app).startDriver(app, 10, 1, ESS::DriverKind::UPDATE, request, id) != Probe::Action::OK);
    request = filter(3);
    assert(ESS::prepareTuningValue(request, ESS::TuningParameter::POSITION_ERROR_ALARM_THRESHOLD, 1));
    assert(host(app).startDriver(app, 11, 1, ESS::DriverKind::UPDATE, request, id) != Probe::Action::OK);
    ESS::DriverRequest zero; // Outside the native range: the core rejects the candidate itself.
    assert(!ESS::prepareTuningValue(zero, ESS::TuningParameter::POSITION_ERROR_ALARM_THRESHOLD, 0) && !zero.fields);
    assert(id == 99 && hardware.writes == writes);
    request = threshold(1);
    assert(host(app).startDriver(app, 12, 1, ESS::DriverKind::UPDATE, request, id) == Probe::Action::OK);
    reply(id, {}); reply(id, words({1}));
    assert(view(id).driverContext->outcome == ESS::DriverOutcome::SUCCESS && hardware.writes == writes + 2);
    // Restoring the default from the lowered value is the same experiment.
    fresh(); read(ESS::DriverGroup::FILTERS, {2, 5, 1, 5, 10, 512}); identity(); ioBaseline(); stationary();
    request = threshold(4000); id = 99;
    assert(host(app).startDriver(app, 13, 1, ESS::DriverKind::UPDATE, request, id) == Probe::Action::OK);
    reply(id, {}); reply(id, words({4000}));
    assert(view(id).driverContext->outcome == ESS::DriverOutcome::SUCCESS);
    // Lowering a stored value above 4000 to the default is the ordinary route.
    fresh(); read(ESS::DriverGroup::FILTERS, {2, 5, 5000, 5, 10, 512}); identity(); ioBaseline(); stationary();
    request = threshold(4000); id = 99;
    assert(host(app).startDriver(app, 14, 1, ESS::DriverKind::UPDATE, request, id) == Probe::Action::OK);
}
Probe::CandidatesView candidates(const char* line) {
    Serial.output.clear(); Serial.input = line;
    for (unsigned i = 0; i < 100 && !Serial.input.empty(); ++i) step();
    for (unsigned i = 0; i < 20; ++i) step();
    Probe::CandidatesView view; Probe::CandidatesCommand show; candidatesCommand(app, show, view); return view;
}
// D6: above 4000 only the value one call names, for the selected axis, binding
// and host session; refused without it and after reset or useaddr.
void thresholdCall() {
    baseline(); const auto writes = hardware.writes; uint32_t id = 99;
    auto request = threshold(8000);
    assert(host(app).startDriver(app, 30, 1, ESS::DriverKind::UPDATE, request, id) != Probe::Action::OK && id == 99);
    assert(candidates("@31 tuning candidates threshold 4000\n").thresholdValue == 0); // Not above the ordinary range.
    assert(Serial.output.find("invalid_arguments") != std::string::npos);
    auto shown = candidates("@32 tuning candidates threshold 8000\n");
    assert(shown.thresholdActive && shown.thresholdValue == 8000 && hardware.writes == writes);
    assert(Serial.output.find("\"command\":\"tuning-candidates\"") != std::string::npos &&
           Serial.output.find("\"bus_traffic\":false") != std::string::npos);
    request = threshold(8001);
    assert(host(app).startDriver(app, 33, 1, ESS::DriverKind::UPDATE, request, id) != Probe::Action::OK && id == 99);
    request = threshold(8000);
    assert(host(app).startDriver(app, 34, 1, ESS::DriverKind::UPDATE, request, id) == Probe::Action::OK);
    reply(id, {}); reply(id, words({8000}));
    assert(view(id).driverContext->outcome == ESS::DriverOutcome::SUCCESS && hardware.writes == writes + 2);
    // The call names one value for the session: a reset drops it.
    for (auto& r : app->records) if (r.operationId && terminal(*app, r)) clearRecord(r);
    read(ESS::DriverGroup::FILTERS, {2, 5, 8000, 5, 10, 512}); identity(); ioBaseline(); stationary();
    candidates("@35 tuning candidates reset\n");
    request = threshold(8000); id = 99;
    assert(host(app).startDriver(app, 36, 1, ESS::DriverKind::UPDATE, request, id) != Probe::Action::OK && id == 99);
    // Back to 4000: the ordinary row from the raised stored value.
    request = threshold(4000);
    assert(host(app).startDriver(app, 37, 1, ESS::DriverKind::UPDATE, request, id) == Probe::Action::OK);
    reply(id, {}); reply(id, words({4000}));
    // useaddr ends the session too.
    baseline(); candidates("@38 tuning candidates threshold 65535\n");
    Serial.input = "@39 useaddr 2\n"; for (unsigned i = 0; i < 50; ++i) step();
    Serial.input = "@40 useaddr 1\n"; for (unsigned i = 0; i < 50; ++i) step();
    assert(!candidates("@41 tuning candidates\n").thresholdActive);
}
// Percent rows (current loop, LA): 75 and 125 % of the pinned first read; the
// pinned word itself is the D7 exact restore; anything else refuses.
void gainRowsAndExactRestore() {
    fresh(); const auto first = read(ESS::DriverGroup::CURRENT_LOOP, {6553, 1024, 102, 409}); identity(); ioBaseline(); stationary();
    const auto writes = hardware.writes;
    unsigned reads = 0;
    for (const uint16_t value : {768, 1280, 1024}) {
        ESS::DriverRequest request;
        assert(ESS::prepareTuningValue(request, ESS::TuningParameter::CURRENT_LOOP_KP, value));
        request.configurationGeneration = app->axis.generation; uint32_t id = 0;
        assert(host(app).startDriver(app, 50, 1, ESS::DriverKind::UPDATE, request, id) == Probe::Action::OK);
        reply(id, {}); reply(id, words({value}));
        const auto& c = *view(id).driverContext;
        assert(c.outcome == ESS::DriverOutcome::SUCCESS && c.prerequisites.exactRestore == (value == 1024));
        if (value == 1024) assert(c.prerequisites.restoreSource.operationId == first);
        // The next candidate needs a fresh read; the pin stays the first one.
        for (auto& r : app->records) if (r.operationId && terminal(*app, r)) clearRecord(r);
        read(ESS::DriverGroup::CURRENT_LOOP, {6553, value, 102, 409}); ioBaseline(); stationary(); reads += 4;
    }
    assert(hardware.writes == writes + 6 + reads);
    for (const uint16_t value : {767, 769, 1279, 2048, 0}) {
        ESS::DriverRequest request;
        assert(ESS::prepareTuningValue(request, ESS::TuningParameter::CURRENT_LOOP_KP, value));
        request.configurationGeneration = app->axis.generation; uint32_t id = 99;
        assert(host(app).startDriver(app, 51, 1, ESS::DriverKind::UPDATE, request, id) != Probe::Action::OK && id == 99);
    }
    // Two fields in one request refuse, even two admitted values.
    ESS::DriverRequest two;
    assert(ESS::prepareTuningValue(two, ESS::TuningParameter::CURRENT_LOOP_KP, 768));
    assert(ESS::prepareTuningValue(two, ESS::TuningParameter::CURRENT_LOOP_KI, 77));
    two.configurationGeneration = app->axis.generation; uint32_t id = 99;
    assert(host(app).startDriver(app, 52, 1, ESS::DriverKind::UPDATE, two, id) != Probe::Action::OK && id == 99);
    // The check reports the decision and sends nothing.
    const auto before = hardware.writes;
    candidates("@53 tuning candidates check current-loop kp 768\n");
    assert(Serial.output.find("\"admitted\":true") != std::string::npos && Serial.output.find("\"rule\":\"row\"") != std::string::npos);
    candidates("@54 tuning candidates check current-loop kp 1024\n");
    assert(Serial.output.find("\"rule\":\"exact_restore\"") != std::string::npos &&
           Serial.output.find("\"pin_operation_id\":" + std::to_string(first)) != std::string::npos);
    candidates("@55 tuning candidates check current-loop kp 769\n");
    assert(Serial.output.find("\"admitted\":false") != std::string::npos &&
           Serial.output.find("\"reason\":\"outside_candidates\"") != std::string::npos);
    assert(hardware.writes == before);
}
// Audit F1: the API checks kind, group and the group's own slot range before
// any indexing, with no traffic.
void candidatesBounds() {
    baseline(); const auto writes = hardware.writes;
    const auto invalid = [](Probe::CandidatesCommandKind kind, ESS::DriverGroup group, uint8_t slot) {
        Probe::CandidatesCommand command; command.kind = kind; command.group = group; command.slot = slot; command.value = 1;
        Probe::CandidatesView out;
        const auto status = tuningCandidates(command, out);
        return !status && status.detail == static_cast<int32_t>(Probe::Action::INVALID);
    };
    using K = Probe::CandidatesCommandKind; using G = ESS::DriverGroup;
    assert(invalid(K::CHECK, G::FILTERS, 255) && invalid(K::CHECK, G::FILTERS, 6) && invalid(K::CHECK, G::CURRENT_LOOP, 4));
    assert(invalid(K::CHECK, G::LA, 8) && invalid(K::CHECK, G::COLLISION, 2) && invalid(K::CHECK, G::CONTROL_SETTINGS, 8));
    assert(invalid(K::CHECK, G::DRIVE, 0) && invalid(K::CHECK, G::IO, 0) && invalid(static_cast<K>(9), G::FILTERS, 0));
    Probe::CandidatesCommand last; last.kind = K::CHECK; last.group = G::COLLISION; last.slot = 1; last.value = 50;
    Probe::CandidatesView out; tuningCandidates(last, out);
    assert(out.checkedAddress == 1 && out.address == 1);
    for (unsigned i = 0; i < 50; ++i) step();
    assert(hardware.writes == writes);
}
// Audit F4: an exact restore above 4000 still needs the D6 call.
void thresholdRestoreNeedsCall() {
    fresh(); read(ESS::DriverGroup::FILTERS, {2, 5, 5000, 5, 10, 512}); identity(); ioBaseline(); stationary();
    auto request = threshold(4000); uint32_t id = 0;
    assert(host(app).startDriver(app, 80, 1, ESS::DriverKind::UPDATE, request, id) == Probe::Action::OK);
    reply(id, {}); reply(id, words({4000}));
    for (auto& r : app->records) if (r.operationId && terminal(*app, r)) clearRecord(r);
    read(ESS::DriverGroup::FILTERS, {2, 5, 4000, 5, 10, 512}); ioBaseline(); stationary();
    candidates("@81 tuning candidates reset\n");
    const auto writes = hardware.writes; request = threshold(5000); id = 99;
    assert(host(app).startDriver(app, 82, 1, ESS::DriverKind::UPDATE, request, id) != Probe::Action::OK && id == 99);
    candidates("@83 tuning candidates check filters deviation-threshold 5000\n");
    assert(Serial.output.find("\"reason\":\"threshold_needs_call\"") != std::string::npos);
    for (unsigned i = 0; i < 50; ++i) step();
    assert(hardware.writes == writes);
    candidates("@84 tuning candidates threshold 5000\n");
    request = threshold(5000);
    assert(host(app).startDriver(app, 85, 1, ESS::DriverKind::UPDATE, request, id) == Probe::Action::OK); // The call admits it.
}
// Wired bench 15: pulse mean 0 is documented but read back 1 on drive 4 (twice),
// so its row starts at 1; pulse low-pass 0 is unmeasured and refused too.
void pulseFilterRows() {
    for (const auto parameter : {ESS::TuningParameter::PULSE_MEAN_FILTER, ESS::TuningParameter::PULSE_LOW_PASS_FILTER}) {
        baseline(); const auto writes = hardware.writes; uint32_t id = 99;
        ESS::DriverRequest request; assert(ESS::prepareTuningValue(request, parameter, 0));
        request.configurationGeneration = app->axis.generation;
        assert(host(app).startDriver(app, 70, 1, ESS::DriverKind::UPDATE, request, id) != Probe::Action::OK && id == 99);
        for (unsigned i = 0; i < 50; ++i) step();
        assert(hardware.writes == writes);
        request = ESS::DriverRequest(); assert(ESS::prepareTuningValue(request, parameter, 1));
        request.configurationGeneration = app->axis.generation;
        assert(host(app).startDriver(app, 71, 1, ESS::DriverKind::UPDATE, request, id) == Probe::Action::OK);
    }
}
// Collision: 200/50 only; the bench's 0/0 (outside 200..4000 and 20..100) is
// written back only as the exact restore of the pinned read.
void collisionRows() {
    fresh(); const auto first = read(ESS::DriverGroup::COLLISION, {0, 0}); identity(); ioBaseline(); stationary();
    ESS::DriverRequest request; request.group = ESS::DriverGroup::COLLISION; request.fields = 1;
    request.tuningValues[0] = 200; request.configurationGeneration = app->axis.generation; uint32_t id = 0;
    assert(host(app).startDriver(app, 60, 1, ESS::DriverKind::UPDATE, request, id) == Probe::Action::OK);
    reply(id, {}); reply(id, words({200}));
    for (auto& r : app->records) if (r.operationId && terminal(*app, r)) clearRecord(r);
    read(ESS::DriverGroup::COLLISION, {200, 0}); ioBaseline(); stationary();
    // The console route: the terminal names the source read of the restore.
    Serial.output.clear(); Serial.input = "@61 tuning collision set threshold 0\n";
    for (unsigned i = 0; i < 100 && !Serial.input.empty(); ++i) step();
    id = app->latestOperationId;
    waitTx(id); assert(hardware.tx[2] == 0x01 && hardware.tx[3] == 0x22 && hardware.tx[4] == 0 && hardware.tx[5] == 0);
    reply(id, {}); reply(id, words({0}));
    assert(view(id).driverContext->prerequisites.restoreSource.operationId == first);
    for (unsigned i = 0; i < 100; ++i) step();
    assert(Serial.output.find("\"exact_restore_source\":" + std::to_string(first)) != std::string::npos);
    for (auto& r : app->records) if (r.operationId && terminal(*app, r)) clearRecord(r);
    read(ESS::DriverGroup::COLLISION, {0, 0}); ioBaseline(); stationary();
    request.tuningValues[0] = 201; request.configurationGeneration = app->axis.generation; id = 99;
    assert(host(app).startDriver(app, 62, 1, ESS::DriverKind::UPDATE, request, id) != Probe::Action::OK && id == 99);
}
// T12: encoder resolution changes refuse (2000 hunted on drive 4); the
// baseline word is still an exact restore. The check sends nothing.
void encoderRow() {
    fresh(); read(ESS::DriverGroup::CONTROL_SETTINGS, {3, 4000, 3000, 2000, 1000, 2000, 1500, 200}); identity(); ioBaseline(); stationary();
    const auto before = hardware.writes;
    candidates("@90 tuning candidates check control encoder-resolution 2000\n");
    assert(Serial.output.find("\"admitted\":false") != std::string::npos &&
           Serial.output.find("\"reason\":\"encoder_change_refused\"") != std::string::npos);
    candidates("@91 tuning candidates check control encoder-resolution 4000\n");
    assert(Serial.output.find("\"rule\":\"exact_restore\"") != std::string::npos);
    candidates("@92 tuning candidates check control encoder-resolution 3000\n");
    assert(Serial.output.find("\"admitted\":false") != std::string::npos &&
           Serial.output.find("\"reason\":\"encoder_change_refused\"") != std::string::npos);
    assert(hardware.writes == before);
}
// Wired bench 05: the input-filter experiment admits MEASURED_INPUT_FILTERS
// only, from and to any value in the set; one FC06 to 0x0108 and its readback.
void measuredFilterSet() {
    for (const uint16_t from : MEASURED_INPUT_FILTERS)
        for (const uint16_t to : MEASURED_INPUT_FILTERS) {
            fresh(); read(ESS::DriverGroup::FILTERS, {from, 5, 4000, 5, 10, 512}); identity(); ioBaseline(); stationary();
            const auto writes = hardware.writes; auto request = filter(to); uint32_t id = 0;
            assert(host(app).startDriver(app, 20, 1, ESS::DriverKind::UPDATE, request, id) == Probe::Action::OK);
            waitTx(id);
            const auto sent = hardware.tx; // Only the filter word: neighbouring fields are not addressed.
            assert(sent.size() == 8 && sent[1] == 6 && sent[2] == 0x01 && sent[3] == 0x08 &&
                   ((sent[4] << 8) | sent[5]) == to);
            reply(id, {}); reply(id, words({to}));
            assert(view(id).driverContext->outcome == ESS::DriverOutcome::SUCCESS && hardware.writes == writes + 2);
        }
    // Outside the set: never-candidates and every prompt 05 candidate the measurement dropped.
    std::vector<uint16_t> excludedValues = {4, 6, 101, 1000, 65535};
    for (const uint16_t candidate : {0, 1, 2, 3, 5, 10, 20, 50, 100})
        if (!measuredInputFilter(candidate)) excludedValues.push_back(candidate);
    for (const uint16_t excluded : excludedValues) {
        baseline(); const auto writes = hardware.writes; uint32_t id = 99; auto request = filter(excluded);
        assert(host(app).startDriver(app, 21, 1, ESS::DriverKind::UPDATE, request, id) != Probe::Action::OK);
        for (unsigned i = 0; i < 100; ++i) step();
        assert(id == 99 && hardware.writes == writes); // Refused before TX.
        // From a stored value outside the set, a set value is admitted (wired bench 15 row).
        fresh(); read(ESS::DriverGroup::FILTERS, {excluded, 5, 4000, 5, 10, 512}); identity(); ioBaseline(); stationary();
        request = filter(2);
        assert(host(app).startDriver(app, 22, 1, ESS::DriverKind::UPDATE, request, id) == Probe::Action::OK);
    }
    // A lost acknowledgement leaves the value uncertain; nothing is replayed.
    const uint16_t largest = MEASURED_INPUT_FILTERS[sizeof(MEASURED_INPUT_FILTERS) / sizeof(MEASURED_INPUT_FILTERS[0]) - 1];
    baseline(); auto request = filter(largest); uint32_t id = 0;
    assert(host(app).startDriver(app, 23, 1, ESS::DriverKind::UPDATE, request, id) == Probe::Action::OK);
    waitTx(id); const auto sent = hardware.writes;
    for (unsigned i = 0; i < 20000 && view(id).pending; ++i) { advanceHardware(hardware.time + 1000); loop(); }
    const auto& lost = *view(id).driverContext;
    assert(!view(id).pending && lost.uncertain && lost.progress[0].execution == ActionExecution::UNKNOWN && !lost.progress[0].readbackKnown);
    for (unsigned i = 0; i < 1000; ++i) { advanceHardware(hardware.time + 1000); loop(); }
    assert(hardware.writes == sent);
}
// Wired bench 15 audit F7: with every pin slot of the group held by other
// drives, a checked read keeps no pin and a forward write refuses before TX.
void fullPinSlotsRefuseForwardWrites() {
    for (const bool full : {true, false}) {
        fresh();
        if (full)
            for (uint8_t i = 0; i < Probe::SETTING_PIN_SLOTS; ++i) {
                auto& pin = app->settingPins[settingGroupIndex(ESS::DriverGroup::FILTERS)][i];
                pin.observation.operationId = 1000 + i; pin.observation.group = ESS::DriverGroup::FILTERS;
                pin.observation.target.address = static_cast<uint8_t>(2 + i); pin.serialGeneration = app->serial.generation;
            }
        read(ESS::DriverGroup::FILTERS, {3, 5, 4000, 5, 10, 512}); identity(); ioBaseline(); stationary();
        assert(!settingPin(*app, ESS::DriverGroup::FILTERS, 1) == full);
        const auto writes = hardware.writes; uint32_t id = 99; auto request = filter(2);
        const bool admitted = host(app).startDriver(app, 24, 1, ESS::DriverKind::UPDATE, request, id) == Probe::Action::OK;
        assert(admitted == !full);
        if (full) {
            assert(id == 99 && !std::strcmp(app->candidateDecision.reason, "pin_required"));
            for (unsigned i = 0; i < 100; ++i) step();
            assert(hardware.writes == writes);
        }
    }
}
// Wired bench 15 audit F8: the owner-level route back after an uncertain write.
// The baseline filter word 4 is outside the measured set, so only the D7 exact
// restore from the pin can write it back.
void exactRestoreAfterUncertainWrite() {
    fresh(); const auto pinRead = read(ESS::DriverGroup::FILTERS, {4, 5, 4000, 5, 10, 512});
    identity(); ioBaseline(); stationary();
    auto request = filter(50); uint32_t id = 0;
    assert(host(app).startDriver(app, 25, 1, ESS::DriverKind::UPDATE, request, id) == Probe::Action::OK);
    waitTx(id); const auto sent = hardware.writes;
    for (unsigned i = 0; i < 20000 && view(id).pending; ++i) { advanceHardware(hardware.time + 1000); loop(); captureTx(); }
    assert(!view(id).pending && view(id).driverContext->uncertain);
    // The restore is refused before TX until transport recovery (when the owner
    // needs it) and a checked read replace the lost prior read.
    stationary(); request = filter(4); uint32_t refused = 99;
    assert(host(app).startDriver(app, 26, 1, ESS::DriverKind::UPDATE, request, refused) != Probe::Action::OK && refused == 99);
    for (unsigned i = 0; i < 1000; ++i) step();
    assert(hardware.writes == sent);
    if (app->owner.needsRecovery()) {
        Serial.input = "@27 recover\n";
        for (unsigned i = 0; i < 20000 && (app->owner.needsRecovery() || !Serial.input.empty()); ++i) step();
        assert(!app->owner.needsRecovery());
    }
    const auto recovered = app->bindingGeneration;
    read(ESS::DriverGroup::FILTERS, {50, 5, 4000, 5, 10, 512}); identity(); ioBaseline(); stationary();
    const auto writesBeforeRestore = hardware.writes;
    request = filter(4);
    assert(host(app).startDriver(app, 28, 1, ESS::DriverKind::UPDATE, request, id) == Probe::Action::OK);
    assert(app->candidateDecision.restore && app->candidateDecision.pin->operationId == pinRead);
    waitTx(id);
    assert(hardware.tx.size() == 8 && hardware.tx[1] == 6 && hardware.tx[2] == 0x01 && hardware.tx[3] == 0x08 &&
           ((hardware.tx[4] << 8) | hardware.tx[5]) == 4); // FC06 0x0108 = 4, nothing else.
    reply(id, {}); reply(id, words({4}));
    const auto& restored = *view(id).driverContext;
    assert(restored.outcome == ESS::DriverOutcome::SUCCESS && !restored.uncertain && restored.progress[0].readbackKnown);
    assert(hardware.writes == writesBeforeRestore + 2 && app->bindingGeneration == recovered); // The restore and its readback.
    for (unsigned i = 0; i < 1000; ++i) step();
    assert(hardware.writes == writesBeforeRestore + 2); // No replay of the uncertain write.
    // The whole test's traffic: the forward write once (no replay through the
    // timeout, recovery, fresh reads, restore and final service), the restore
    // once, then its readback as the last frame; no other write.
    assert(!txGaps && txLog.size() == hardware.writes);
    const auto fc06 = [](uint16_t value) {
        std::vector<uint8_t> f = {1, 6, 0x01, 0x08, static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value)};
        TestCrc::appendCrc(f); return f;
    };
    std::size_t forward = 0, restores = 0, writes = 0, restoreAt = 0;
    for (std::size_t i = 0; i < txLog.size(); ++i) {
        const auto& f = txLog[i];
        if (f == fc06(50)) ++forward;
        if (f == fc06(4)) { ++restores; restoreAt = i; }
        if (f.size() > 1 && (f[1] == 6 || f[1] == 16)) ++writes;
    }
    assert(forward == 1 && restores == 1 && writes == 2 && restoreAt + 2 == txLog.size());
    std::vector<uint8_t> readback = {1, 3, 0x01, 0x08, 0, 1}; TestCrc::appendCrc(readback);
    assert(txLog.back() == readback);
}
void failedRefreshPreservesBaseline() {
    fresh(); const auto old = read(ESS::DriverGroup::FILTERS, {2, 5, 4000, 5, 10, 512});
    const auto cached = tuningCache(*app, ESS::DriverGroup::FILTERS);
    app->axis.originKnown = true; app->movePrerequisites.readinessQualified = true;
    const auto generation = app->axis.generation;
    ESS::DriverRequest request; request.group = ESS::DriverGroup::FILTERS;
    uint32_t id = 0;
    assert(host(app).startDriver(app, 9, 1, ESS::DriverKind::READ, request, id) == Probe::Action::OK);
    reply(id, words({2, 5, 4000, 6}));
    auto malformed = words({10, 512}); malformed.back() ^= 1;
    reply(id, malformed);
    assert(!view(id).pending && view(id).driverContext->outcome != ESS::DriverOutcome::SUCCESS);
    assert(!tuningCache(*app, ESS::DriverGroup::FILTERS).operationId &&
           tuningCache(*app, ESS::DriverGroup::FILTERS).raw[3] == cached.raw[3]);
    assert(app->axis.generation > generation && !app->axis.originKnown && !app->movePrerequisites.readinessQualified);
    const auto invalidated = app->axis.generation;
    for (unsigned i = 0; i < 10; ++i) step();
    assert(app->axis.generation == invalidated); // Repeated service does not repeat invalidation.
    assert(view(old).driverContext->outcome == ESS::DriverOutcome::SUCCESS);
}
} // namespace
int main() {
    readsAndChangedCompletion(); safeFilterAndGuards(); passiveTuningInputs(); failuresAndRecovery(); alarmThresholdExperiment();
    failedRefreshPreservesBaseline(); measuredFilterSet(); thresholdCall(); gainRowsAndExactRestore(); collisionRows(); encoderRow(); pulseFilterRows(); candidatesBounds(); thresholdRestoreNeedsCall();
    fullPinSlotsRefuseForwardWrites(); exactRestoreAfterUncertainWrite();
    if (app) { app->~App(); std::free(app); app = nullptr; }
}
