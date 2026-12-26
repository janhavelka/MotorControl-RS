// SPDX-License-Identifier: MIT
// Actual cooperative application; all qualifications are simulated fixtures.
#include "../examples/probe_cli/ProbeApp.cpp"
#include "ActionEvidenceChecks.h"
#include "fakes/esp32_uart/UsbConsoleFixture.h"
#if MOTORCONTROLRS_TEST_IDF
#include "fakes/esp32_uart/FakeUsb.h"
#include "../examples/probe_idf/main/IdfPlatform.cpp"
#include "../examples/common/BoardPins.h"
#else
#include "../examples/probe_cli/ArduinoPlatform.cpp"
#include "../examples/probe_cli/main.cpp"
#endif
#include "TestCrc.h"
#include <cassert>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <vector>
namespace {
using namespace MotorControlRS;
unsigned baselineWrites = 0;
// Report traffic after the explicitly checked setup without clearing fake UART
// counters or hiding unexpected writes performed by installation/admission.
unsigned sentCount() { return hardware.writes - baselineWrites; }
void fresh() {
    if (app) { app->~App(); std::free(app); app = nullptr; }
    uart.~Esp32S3Uart(); new (&uart) Esp32S3Uart;
    resetHardware(); resetUsbConsole(); platformReady = writeResponseConfirmed = false;
    assert(beginApplication({Board::kRs485TxPin, Board::kRs485RxPin, Board::kRs485DeRePin,
        Board::kRs485DeReActiveHigh}, Board::kRs485ReceiverDisabledDuringTransmit));
    assert(app && !hardware.writes);
    hardware.txCharacterUs = 87; assert(uart.startCapture(20, timing().holdUs));
    baselineWrites = 0;
}
void step() { advanceHardware(hardware.time + 10); serviceApplication(); }
void pump(unsigned n = 1000) { while (n--) step(); }
Probe::ResultView view(uint32_t id) { Probe::ResultView v; assert(host(app).result(app, id, v)); return v; }
using TestCrc::crc;
std::vector<uint8_t> words(std::initializer_list<uint16_t> values) {
    std::vector<uint8_t> result = {1,3,static_cast<uint8_t>(values.size()*2)};
    for (const auto value : values) { result.push_back(static_cast<uint8_t>(value >> 8)); result.push_back(static_cast<uint8_t>(value)); }
    return crc(result);
}
std::vector<uint8_t> words(uint16_t a, uint16_t b) { return crc({1,3,4,static_cast<uint8_t>(a >> 8),static_cast<uint8_t>(a),static_cast<uint8_t>(b >> 8),static_cast<uint8_t>(b)}); }
std::vector<uint8_t> observed(uint16_t motion, uint16_t inputs = 0, uint16_t alarm = 0) { return words({alarm,motion,inputs}); }
// Cross an idle observation wait in one hop; nothing can reach the bus during it.
void crossPollWait(uint32_t id) {
    const auto* record = findRecord(*app,id);
    if (record->kind == App::OperationKind::HOME && !record->requestId.owner && record->home.eligibleUs > hardware.time)
        advanceHardware(record->home.eligibleUs);
}
void waitTx(uint32_t id) {
    crossPollWait(id);
    for (unsigned i = 0; i < 25000 && !app->owner.txAccepted(findRecord(*app,id)->requestId); ++i) step();
    assert(app->owner.txAccepted(findRecord(*app,id)->requestId));
}
void reply(uint32_t id, const std::vector<uint8_t>& given = {}) {
    const auto initial = view(id); const auto token = initial.homeContext ? initial.homeContext->step : initial.actionContext->step;
    waitTx(id);
    if (initial.homeContext && token >= 2) {
        const auto expected = initial.homeContext->phase == ESS::HomePhase::ZERO_CHECK ?
            crc({1,3,0,10,0,2}) : crc({1,3,0,6,0,3});
        assert(hardware.tx == expected);
    }
    const auto response = given.empty() ? crc(std::vector<uint8_t>(hardware.tx.begin(), hardware.tx.begin()+6)) : given;
    scheduleReply(std::max(hardware.writeStarted + hardware.tx.size()*87 + 1000, hardware.time + 1000), response);
    for (unsigned i = 0; i < 25000 && view(id).pending; ++i) {
        const auto current = view(id); if ((current.homeContext ? current.homeContext->step : current.actionContext->step) != token) break; step();
    }
    const auto result = view(id);
    assert(!result.pending || (result.homeContext ? result.homeContext->step : result.actionContext->step) != token);
}
// Answer every remaining poll with one frame until the operation ends itself.
void serveUntilTerminal(uint32_t id, const std::vector<uint8_t>& frame) {
    while (view(id).pending) {
        crossPollWait(id); serviceApplication();
        for (unsigned i = 0; i < 1000 && view(id).pending && !app->owner.txAccepted(findRecord(*app,id)->requestId); ++i) step();
        if (view(id).pending) reply(id,frame);
    }
}
ESS::HomeRequest request(int method = 35) {
    ESS::HomeRequest r; r.method = static_cast<ESS::HomingMethod>(method); r.configurationGeneration = app->axis.generation; return r;
}
void readReply(uint32_t id, const std::vector<uint8_t>& bytes) {
    const auto token = view(id).typedRead->step;
    waitTx(id);
    scheduleReply(std::max(hardware.writeStarted + hardware.tx.size()*87 + 1000, hardware.time + 1000), bytes);
    for (unsigned i = 0; i < 25000 && view(id).pending && view(id).typedRead->step == token; ++i) step();
    assert(!view(id).pending || view(id).typedRead->step != token);
}
// Settle real transport while deliberately deferring application harvest. This
// models a retained completion delivered after another operation changes state.
void ownerReply(uint32_t id, const std::vector<uint8_t>& bytes) {
    const auto pending = findRecord(*app,id)->requestId;
    const auto ownerTurn = []() { advanceHardware(hardware.time + 10); app->owner.service(uart.sample()); };
    for (unsigned i = 0; i < 25000 && !app->owner.txAccepted(pending); ++i) ownerTurn();
    assert(app->owner.txAccepted(pending));
    scheduleReply(std::max(hardware.writeStarted + hardware.tx.size()*87 + 1000, hardware.time + 1000),bytes);
    for (unsigned i = 0; i < 25000 && !app->owner.result(pending); ++i) ownerTurn();
    const auto* result = app->owner.result(pending);
    assert(result && result->outcome == Rtu::Outcome::SUCCESS && result->transport.closureQualified);
}
void command(const std::string& text);
void emitRetainedResult(uint32_t id) {
    command("@950 result " + std::to_string(id) + "\n"); pump(64);
    std::fwrite(Serial.output.data(),1,Serial.output.size(),stdout);
}
void checkedBaseline(int method = 35, bool oldHomed = false, uint16_t polarity = 0,
                     uint16_t firstFunction = 0, uint16_t inputs = 0, uint16_t secondFunction = 0,
                     uint16_t fourthFunction = 0) {
    writeResponseConfirmed = true; // Explicit simulated UART topology only.
    command("@90 read config\n"); const uint32_t config = app->latestOperationId;
    readReply(config,words({0,1000})); readReply(config,words({0,0,0}));
    readReply(config,words({0,0,0})); readReply(config,words({polarity,firstFunction,secondFunction,0,fourthFunction}));
    readReply(config,words({3,4000})); pump(64);
    assert(app->configuration.operationId == config && releaseOperation(config));
    command("@91 read state\n"); const uint32_t state = app->latestOperationId;
    readReply(state,words({0,static_cast<uint16_t>(oldHomed ? 3 : 1),inputs,0,0,0,0})); pump(64);
    assert(releaseOperation(state));
    uint32_t parameters = 0; assert(submitHomingParameterRead(parameters));
    readReply(parameters,words({7,static_cast<uint16_t>(method),60,30,100,0,0})); pump(64);
    assert(app->homingParameters.operationId == parameters && releaseOperation(parameters));
}
ESS::HomePrerequisites supplied(int method = 35) {
    ESS::HomePrerequisites p; p.target = app->axis.target; p.configurationGeneration = app->axis.generation;
    // These explicit simulated fixture facts come from the caller, never from
    // the requested intent or a successful register read.
    p.qualifiedMethod = static_cast<ESS::HomingMethod>(method);
    p.qualifiedSearchSpeed = 60; p.qualifiedReturnSpeed = 30; p.qualifiedRampTime = 100;
    p.methodQualified = p.nativeRatesQualified = p.nativeRampQualified = p.zeroOffsetQualified = p.auxiliaryQualified = true;
    p.inputsQualified = p.indexQualified = p.readinessQualified = p.referenceSemanticsQualified = true;
    p.qualifiedUs = hardware.time; p.qualificationMaximumAgeUs = 1000000; p.maximumAgeUs = 1000000;
    p.inputPolarity = app->configuration.raw.inputPolarity;
    for (unsigned i = 0; i < 4; ++i) {
        p.inputFunctions[i] = app->configuration.raw.inputFunctions[i]; p.inputWiring[i] = app->inputWiring[i];
    }
    return p;
}
ESS::HomePrerequisites installed(bool expectedValid = true) {
    ESS::HomePrerequisites p; bool valid = !expectedValid;
    assert(inspectHomeQualification(p,valid) && valid == expectedValid); return p;
}
void qualify(bool oldHomed = false, int method = 35, uint16_t inputs = 0, uint16_t polarity = 0) {
    const bool limit = method == 1 || method == 2 || method == 17 || method == 18;
    const bool origin = (method >= 3 && method <= 6) || (method >= 19 && method <= 22);
    const bool positive = (method >= 7 && method <= 10) || (method >= 23 && method <= 26);
    const bool negative = (method >= 11 && method <= 14) || (method >= 27 && method <= 30);
    if (positive || negative) command("@88 wiring x1 connected\n");
    if (limit || origin || positive || negative) command("@89 wiring x0 connected\n");
    checkedBaseline(method,oldHomed,polarity,(origin || positive || negative) ? 1 : limit ? (method == 2 || method == 18 ? 2 : 3) : 0,inputs,positive ? 2 : negative ? 3 : 0);
    auto qualification = supplied(method);
    if (limit) qualification.availableInputs = method == 2 || method == 18 ? 2 : 4;
    if (origin) qualification.availableInputs = 1;
    if (positive) qualification.availableInputs = 3;
    if (negative) qualification.availableInputs = 5;
    if (method >= 17 && method <= 30) qualification.indexQualified = false;
    const auto writes = hardware.writes; assert(installHomeQualification(qualification));
    assert(hardware.writes == writes && installed().qualifiedMethod == static_cast<ESS::HomingMethod>(method));
    baselineWrites = hardware.writes;
    // Independent host coordinate setup makes subsequent invalidation visible.
    app->axis.originKnown = true; app->axis.originNative = 77; app->axis.originSource = ScaleSource::QUALIFIED;
}
uint32_t admit(int method = 35) {
    uint32_t id = 0; assert(submitHome(request(method),id));
    assert(id && view(id).homeContext && axisReserved(*app,1)); return id;
}
ESS::HomeContext copiedHome(uint32_t id) {
    ESS::HomeContext copy; assert(copyHomeResult(id,copy)); return copy;
}
void limitBranchesThroughPublicAndConsoleRoutes() {
    // Physical PDF32,33,50-51: inactive1/17 search negative, inactive2
    // positive; all reverse onto the effective release edge. Active branches
    // start directly at low speed. The drive owns that path, not these samples.
    for (const int method : {1,2,17,18}) for (const bool active : {false,true})
        for (const bool console : {false,true}) {
            fresh(); qualify(true,method,active ? 1 : 0,1);
            const auto qualification = installed();
            assert(qualification.inputFunctions[0] == (method == 2 || method == 18 ? 2 : 3));
            assert(qualification.indexQualified == (method < 17));
            uint32_t id = 0;
            if (console) {
                command("@80 home " + std::to_string(method) + " 60 30 100 zero\n");
                id = app->latestOperationId;
                assert(id && view(id).homeContext && !findRecord(*app,id)->programmaticHome);
            } else id = admit(method);
            const auto admitted = *view(id).homeContext;
            assert(admitted.prerequisites.observeInputs && admitted.prerequisites.rawInputs == (active ? 1 : 0));
            assert(admitted.prerequisites.inputPolarity == 1); // Logical level is not inverted twice.
            reply(id);
            assert(hardware.tx == crc({1,16,0,0x31,0,6,12,0,static_cast<uint8_t>(method),0,60,0,30,0,100,0,0,0,0}));
            reply(id); assert(hardware.tx == crc({1,6,0,0x27,0,16}));
            reply(id,observed(4,active ? 1 : 0));
            if (!active) reply(id,observed(4,1));
            assert(view(id).pending && !app->coordinateReference.nativeKnown);
            reply(id,observed(3,0)); reply(id,words(0,0));
            const auto complete = *view(id).homeContext;
            assert(!view(id).pending && complete.state == ActionState::SUCCEEDED &&
                complete.runningObserved && complete.homedLowObserved && complete.inputsObserved &&
                !complete.rawInputs && complete.completion == ActionCompletion::OBSERVED &&
                app->coordinateReference.nativeKnown && !app->axis.originKnown);
            assert(sentCount() == (active ? 5U : 6U));
            command("@81 result " + std::to_string(id) + "\n");
            assert(Serial.output.find("\"method\":" + std::to_string(method) + ",") != std::string::npos &&
                Serial.output.find("\"completion\":\"observed\"") != std::string::npos);
            const auto writes = sentCount(); pump(); assert(sentCount() == writes);
            assert(releaseOperation(id));
            ESS::HomeContext unchanged; unchanged.operationId = 777;
            assert(!copyHomeResult(id,unchanged) && unchanged.operationId == 777);
        }
}
struct OriginBranch {
    int method;
    bool index, rising;
};
// Independently read physical PDF34-37 and52-55. The comments give the drive's
// inactive / active path; the scripted logical samples do not measure direction
// or prove observation of a physical edge or internal Z pulse.
const OriginBranch ORIGIN_BRANCHES[] = {
    {3, true, false},   // p34: +H to rising, reverse -L / -L; falling then first Z.
    {4, true, true},    // p34-35: +L / -H to falling, reverse +L; rising then first Z.
    {5, true, false},   // p35-36: -H to rising, reverse +L / +L; falling then first Z.
    {6, true, true},    // p36-37: -L / +H to falling, reverse -L; rising then first Z.
    {19, false, false}, // p52: +H to rising, reverse -L / -L; falling origin reference.
    {20, false, true},  // p52-53: +L / -H to falling, reverse +L; rising origin reference.
    {21, false, false}, // p53-54: -H to rising, reverse +L / +L; falling origin reference.
    {22, false, true},  // p54-55: -L / +H to falling, reverse -L; rising origin reference.
};
void originBranchesThroughPublicAndConsoleRoutes() {
    for (const auto& source : ORIGIN_BRANCHES) for (const bool active : {false,true})
        for (const bool console : {false,true}) {
            fresh(); qualify(true,source.method,active ? 1 : 0,1);
            const auto qualification = installed();
            assert(qualification.inputFunctions[0] == 1 && qualification.availableInputs == 1 &&
                qualification.indexQualified == source.index);
            uint32_t id = 0;
            if (console) {
                command("@80 home " + std::to_string(source.method) + " 60 30 100 zero\n");
                id = app->latestOperationId;
                assert(id && view(id).homeContext && !findRecord(*app,id)->programmaticHome);
            } else id = admit(source.method);
            const auto admitted = *view(id).homeContext;
            assert(admitted.prerequisites.observeInputs && admitted.prerequisites.rawInputs == (active ? 1 : 0) &&
                admitted.prerequisites.inputPolarity == 1 && admitted.prerequisites.indexQualified == source.index);
            reply(id);
            assert(hardware.tx == crc({1,16,0,0x31,0,6,12,0,static_cast<uint8_t>(source.method),0,60,0,30,0,100,0,0,0,0}));
            reply(id); assert(hardware.tx == crc({1,6,0,0x27,0,16}));
            reply(id,observed(4,active ? 1 : 0));
            // Falling methods first acquire an inactive origin; rising methods
            // first leave an active origin. All eight have separate source rows.
            const bool intermediate = active == source.rising;
            if (intermediate) reply(id,observed(4,active ? 0 : 1));
            assert(view(id).pending && !app->coordinateReference.nativeKnown);
            reply(id,observed(3,source.rising ? 1 : 0)); reply(id,words(0,0));
            const auto complete = *view(id).homeContext;
            assert(!view(id).pending && complete.state == ActionState::SUCCEEDED && complete.inputsObserved &&
                complete.runningObserved && complete.homedLowObserved && complete.rawInputs == (source.rising ? 1 : 0) &&
                complete.completion == ActionCompletion::OBSERVED && app->coordinateReference.nativeKnown && !app->axis.originKnown);
            assert(sentCount() == (intermediate ? 6U : 5U));
            command("@81 result " + std::to_string(id) + "\n");
            assert(Serial.output.find("\"method\":" + std::to_string(source.method) + ",") != std::string::npos &&
                Serial.output.find("\"completion\":\"observed\"") != std::string::npos);
            const auto writes = sentCount(); pump(); assert(sentCount() == writes && releaseOperation(id));
        }
}
enum class StartingLocation { APPROACH, FAR_SIDE, ORIGIN_ACTIVE };
struct LimitAssistedBranch {
    int method;
    StartingLocation location;
    bool index;
    uint8_t samples[6]; // X0 origin, X1 required limit; possible samples, not physical proof.
    uint8_t count;
};
// Independently transcribed physical PDF37-43 and55-61. All three spatial
// locations are explicit even though APPROACH and FAR_SIDE both start at IO=0.
// The drive owns every intermediate speed/direction/reversal below.
const LimitAssistedBranch POSITIVE_BRANCHES[] = {
    // 7 p37-39: approach +H O-rise, reverse -L; far +H limit, -H O-rise then -L;
    // active direct -L. All end at first Z after O-fall in negative direction.
    {7,StartingLocation::APPROACH,true,{0,1,0},3},
    {7,StartingLocation::FAR_SIDE,true,{0,2,0,1,0},5},
    {7,StartingLocation::ORIGIN_ACTIVE,true,{1,0},2},
    // 8 p39-40: approach +H O-rise, -L O-fall, reverse +L O-rise; far first
    // +H limit, -H O-rise then the -L/+L return; active starts -L. Then Z.
    // p40(c) says valid and depicts active; no inactive-caption conflict here.
    {8,StartingLocation::APPROACH,true,{0,1,0,1},4},
    {8,StartingLocation::FAR_SIDE,true,{0,2,0,1,0,1},6},
    {8,StartingLocation::ORIGIN_ACTIVE,true,{1,0,1},3},
    // 9 p40-42: approach +H O-rise, +L O-fall, -L O-rise; far +H limit,
    // -H O-rise, reverse +L O-fall, -L O-rise; active +L then -L. Then Z.
    {9,StartingLocation::APPROACH,true,{0,1,0,1},4},
    {9,StartingLocation::FAR_SIDE,true,{0,2,0,1,0,1},6},
    {9,StartingLocation::ORIGIN_ACTIVE,true,{1,0,1},3},
    // 10 p42-43: approach +H O-rise then +L O-fall; far +H limit, -H O-rise,
    // reverse +L O-fall; active direct +L. First Z follows falling in + direction.
    // p43(c) says invalid but the drawing and direct low-speed exit start active.
    {10,StartingLocation::APPROACH,true,{0,1,0},3},
    {10,StartingLocation::FAR_SIDE,true,{0,2,0,1,0},5},
    {10,StartingLocation::ORIGIN_ACTIVE,true,{1,0},2},
    // 23 p55-57: independently reviewed +H/-L approach, +H limit/-H/-L far
    // path, direct -L active; stop at negative O-fall without Z.
    {23,StartingLocation::APPROACH,false,{0,1,0},3},
    {23,StartingLocation::FAR_SIDE,false,{0,2,0,1,0},5},
    {23,StartingLocation::ORIGIN_ACTIVE,false,{1,0},2},
    // 24 p57-58: +H/-L/+L approach, +H limit/-H/-L/+L far path, -L/+L
    // active; stop at positive O-rise without Z.
    {24,StartingLocation::APPROACH,false,{0,1,0,1},4},
    {24,StartingLocation::FAR_SIDE,false,{0,2,0,1,0,1},6},
    {24,StartingLocation::ORIGIN_ACTIVE,false,{1,0,1},3},
    // 25 p58-60: +H/+L/-L approach, +H limit/-H/+L/-L far path, +L/-L
    // active; stop at negative O-rise without Z.
    {25,StartingLocation::APPROACH,false,{0,1,0,1},4},
    {25,StartingLocation::FAR_SIDE,false,{0,2,0,1,0,1},6},
    {25,StartingLocation::ORIGIN_ACTIVE,false,{1,0,1},3},
    // 26 p60-61: +H/+L approach, +H limit/-H/+L far path, direct +L active;
    // stop at positive O-fall without Z. p61(c) incorrectly calls active invalid.
    {26,StartingLocation::APPROACH,false,{0,1,0},3},
    {26,StartingLocation::FAR_SIDE,false,{0,2,0,1,0},5},
    {26,StartingLocation::ORIGIN_ACTIVE,false,{1,0},2}
};
// Independently reviewed physical PDF44-50 and61-67. X1 is function3 here,
// so sample2 means the required negative limit, not the positive limit.
// Each reversal includes a stop; H-to-L in the same direction is a slowdown.
const LimitAssistedBranch NEGATIVE_BRANCHES[] = {
    // 11 p44-45: approach -H O-rise, reverse +L O-fall; far -H limit,
    // +H O-rise then +L O-fall; active direct +L. First Z follows positive fall.
    {11,StartingLocation::APPROACH,true,{0,1,0},3},
    {11,StartingLocation::FAR_SIDE,true,{0,2,0,1,0},5},
    {11,StartingLocation::ORIGIN_ACTIVE,true,{1,0},2},
    // 12 p45-47: approach -H O-rise, +L O-fall, -L O-rise; far -H limit,
    // +H O-rise then +L O-fall, -L O-rise; active +L/-L. Then first Z.
    {12,StartingLocation::APPROACH,true,{0,1,0,1},4},
    {12,StartingLocation::FAR_SIDE,true,{0,2,0,1,0,1},6},
    {12,StartingLocation::ORIGIN_ACTIVE,true,{1,0,1},3},
    // 13 p47-48: approach -H O-rise, -L O-fall, +L O-rise; far -H limit,
    // +H O-rise, reverse -L O-fall, +L O-rise; active -L/+L. Then first Z.
    // p48(c) calls the origin invalid, but its drawing starts active.
    {13,StartingLocation::APPROACH,true,{0,1,0,1},4},
    {13,StartingLocation::FAR_SIDE,true,{0,2,0,1,0,1},6},
    {13,StartingLocation::ORIGIN_ACTIVE,true,{1,0,1},3},
    // 14 p49-50: approach -H O-rise then -L O-fall; far -H limit,
    // +H O-rise, reverse -L O-fall; active direct -L. Then first Z.
    // p50(c) calls the origin invalid but depicts an active direct exit.
    {14,StartingLocation::APPROACH,true,{0,1,0},3},
    {14,StartingLocation::FAR_SIDE,true,{0,2,0,1,0},5},
    {14,StartingLocation::ORIGIN_ACTIVE,true,{1,0},2},
    // 27 p61-63 independently: -H/+L approach, -H limit/+H/+L far,
    // direct +L active. Stop at positive O-fall without Z.
    {27,StartingLocation::APPROACH,false,{0,1,0},3},
    {27,StartingLocation::FAR_SIDE,false,{0,2,0,1,0},5},
    {27,StartingLocation::ORIGIN_ACTIVE,false,{1,0},2},
    // 28 p63-64: direct -H O-rise/+L O-fall/-L O-rise; far -H limit,
    // +H O-rise/+L O-fall/-L O-rise; active +L/-L. Stop at negative rise.
    // p63(a) prose is direct but its drawing is far-side; p64 drawing after
    // (b) is direct despite far-side prose. Identify by spatial path, not letter.
    {28,StartingLocation::APPROACH,false,{0,1,0,1},4},
    {28,StartingLocation::FAR_SIDE,false,{0,2,0,1,0,1},6},
    {28,StartingLocation::ORIGIN_ACTIVE,false,{1,0,1},3},
    // 29 p64-66: -H/-L/+L direct, -H limit/+H/-L/+L far, -L/+L active.
    // Stop at positive rise, no Z. p65(c) says invalid; p66 drawing is active.
    {29,StartingLocation::APPROACH,false,{0,1,0,1},4},
    {29,StartingLocation::FAR_SIDE,false,{0,2,0,1,0,1},6},
    {29,StartingLocation::ORIGIN_ACTIVE,false,{1,0,1},3},
    // 30 p66-67: -H/-L direct, -H limit/+H/-L far, direct -L active.
    // Stop at negative fall, no Z. p67(c) says invalid but depicts active.
    {30,StartingLocation::APPROACH,false,{0,1,0},3},
    {30,StartingLocation::FAR_SIDE,false,{0,2,0,1,0},5},
    {30,StartingLocation::ORIGIN_ACTIVE,false,{1,0},2}
};
template<size_t N> void limitAssistedBranchesThroughRoutes(const LimitAssistedBranch (&branches)[N],
                                                         uint8_t roles, uint16_t limitFunction) {
    unsigned checked = 0;
    for (const auto& source : branches) for (const bool console : {false,true}) {
        ++checked;
        const uint16_t initial = source.location == StartingLocation::ORIGIN_ACTIVE ? 1 : 0;
        const uint16_t polarity = console ? 1 : 2; // Opposite terminal polarities still report logical levels.
        fresh(); qualify(true,source.method,initial,polarity);
        const auto qualification = installed();
        assert(qualification.availableInputs == roles && qualification.inputFunctions[0] == 1 &&
            qualification.inputFunctions[1] == limitFunction && qualification.indexQualified == source.index);
        uint32_t id = 0;
        if (console) {
            command("@80 home " + std::to_string(source.method) + " 60 30 100 zero\n");
            id = app->latestOperationId;
            assert(id && view(id).homeContext && !findRecord(*app,id)->programmaticHome);
        } else id = admit(source.method);
        const auto admitted = *view(id).homeContext;
        assert(admitted.prerequisites.rawInputs == initial && admitted.prerequisites.inputPolarity == polarity &&
            admitted.prerequisites.inputWiring[0] == InputWiring::CONNECTED &&
            admitted.prerequisites.inputWiring[1] == InputWiring::CONNECTED &&
            admitted.prerequisites.indexQualified == source.index);
        reply(id);
        assert(hardware.tx == crc({1,16,0,0x31,0,6,12,0,static_cast<uint8_t>(source.method),0,60,0,30,0,100,0,0,0,0}));
        reply(id); assert(hardware.tx == crc({1,6,0,0x27,0,16}));
        for (unsigned sample = 0; sample + 1 < source.count; ++sample) {
            reply(id,observed(4,source.samples[sample]));
            assert(view(id).pending && !app->coordinateReference.nativeKnown);
        }
        const auto finalSample = source.samples[source.count-1];
        reply(id,observed(3,finalSample));
        assert(view(id).pending && view(id).homeContext->phase == ESS::HomePhase::ZERO_CHECK &&
            !app->coordinateReference.nativeKnown);
        reply(id,words(0,0));
        const auto complete = *view(id).homeContext;
        assert(!view(id).pending && complete.state == ActionState::SUCCEEDED && complete.inputsObserved &&
            complete.runningObserved && complete.homedLowObserved && complete.rawInputs == finalSample &&
            complete.completion == ActionCompletion::OBSERVED && app->coordinateReference.nativeKnown);
        assert(sentCount() == source.count + 3U);
        command("@81 result " + std::to_string(id) + "\n");
        assert(Serial.output.find("\"method\":" + std::to_string(source.method) + ",") != std::string::npos &&
            Serial.output.find("\"completion\":\"observed\"") != std::string::npos);
        const auto writes = sentCount(); pump(); assert(sentCount() == writes && releaseOperation(id));
    }
    assert(checked == 48);
}
void limitAssistedAdmissionUsesBothInputs() {
    for (const int method : {7,8,9,10,11,12,13,14,23,24,25,26,27,28,29,30}) {
        const uint16_t requiredLimit = (method >= 11 && method <= 14) || method >= 27 ? 3 : 2;
        const uint8_t roles = requiredLimit == 3 ? 5 : 3;
        // Even the easy approaching-side path must have BOTH source dependencies.
        for (unsigned fault = 0; fault < 7; ++fault) {
            fresh(); command("@88 wiring x0 connected\n");
            if (fault != 3) command("@89 wiring x1 connected\n");
            const uint16_t origin = fault == 0 ? 0 : 1;
            const uint16_t limit = fault == 1 ? 0 : fault == 2 ? (requiredLimit == 3 ? 2 : 3) : requiredLimit;
            checkedBaseline(method,false,fault == 6 ? 16 : 1,origin,0,limit);
            auto candidate = supplied(method); candidate.availableInputs = origin ? 1 : 0;
            if (limit && fault != 3) candidate.availableInputs |= static_cast<uint8_t>(1u << (limit-1));
            if (fault == 4) candidate.inputPolarity ^= 2; // Required-limit polarity disagrees with readback.
            if (fault == 5) { candidate.inputFunctions[0] = requiredLimit; candidate.inputFunctions[1] = 1; }
            const auto before = hardware.writes;
            assert(!installHomeQualification(candidate) && hardware.writes == before);
            uint32_t unchanged = 77;
            assert(!submitHome(request(method),unchanged) && unchanged == 77 && hardware.writes == before);
        }
        // One checked IO word carries both origin and limit levels and its config
        // identity. It cannot be combined with a newer function/polarity snapshot.
        fresh(); qualify(false,method); const auto oldIO = app->stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::IO)];
        checkedBaseline(method,false,2,1,0,requiredLimit);
        auto candidate = supplied(method); candidate.availableInputs = roles;
        assert(installHomeQualification(candidate));
        assert(oldIO.value.configOperationId != app->configuration.operationId);
        app->stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::IO)] = oldIO;
        const auto before = hardware.writes;
        assert(!installHomeQualification(candidate) && hardware.writes == before);
        uint32_t unchanged = 77;
        assert(!submitHome(request(method),unchanged) && unchanged == 77 && hardware.writes == before);
    }
}
void switchAdmissionUsesCheckedFacts() {
    for (const int method : {1,2,3,4,5,6,7,8,9,10,11,12,13,14,17,18,19,20,21,22,23,24,25,26,27,28,29,30}) {
        fresh(); qualify(false,method); const auto qualified = installed();
        for (unsigned fault = 0; fault < 12; ++fault) {
            auto candidate = qualified;
            if (fault == 0) candidate.inputFunctions[0] = qualified.inputFunctions[0] == 2 ? 3 : 2;
            if (fault == 1) candidate.inputFunctions[0] = 0;
            if (fault == 2) candidate.inputWiring[0] = InputWiring::UNCONNECTED;
            if (fault == 3) candidate.inputWiring[0] = InputWiring::UNKNOWN;
            if (fault == 4) candidate.inputPolarity ^= 1;
            if (fault == 5) candidate.availableInputs = 0;
            if (fault == 6) ++candidate.target.generation;
            if (fault == 7) ++candidate.configurationGeneration;
            if (fault == 8) candidate.methodQualified = false;
            if (fault == 9) candidate.inputsQualified = false;
            if (fault == 10) candidate.maximumAgeUs = 1;
            if (fault == 11) candidate.qualifiedUs = hardware.time + 1;
            assert(!installHomeQualification(candidate) && !sentCount());
        }
        if (method < 17) {
            auto noIndex = qualified; noIndex.indexQualified = false;
            assert(!installHomeQualification(noIndex) && !sentCount());
        } else assert(!qualified.indexQualified);
        for (unsigned fault = 0; fault < 9; ++fault) {
            auto candidate = request(method);
            if (fault == 0) ++candidate.configurationGeneration;
            if (fault == 1) candidate.searchSpeed = 4;
            if (fault == 2) candidate.searchSpeed = 3001;
            if (fault == 3) candidate.returnSpeed = 4;
            if (fault == 4) candidate.returnSpeed = 301;
            if (fault == 5) candidate.rampTime = 29;
            if (fault == 6) candidate.rampTime = 2001;
            if (fault == 7) candidate.offset = 1;
            if (fault == 8) candidate.method = ESS::HomingMethod::COLLISION_MINUS_1;
            uint32_t unchanged = 77;
            assert(!submitHome(candidate,unchanged) && unchanged == 77 && !sentCount());
        }
        // Real IO readback with undocumented logical bits cannot install facts.
        fresh(); command("@89 wiring x0 connected\n");
        if (qualified.inputFunctions[1] != 0) command("@88 wiring x1 connected\n");
        checkedBaseline(method,false,0,qualified.inputFunctions[0],16,qualified.inputFunctions[1]);
        auto badLevels = supplied(method); badLevels.availableInputs = qualified.availableInputs;
        const auto before = hardware.writes;
        assert(!installHomeQualification(badLevels) && hardware.writes == before);
        // Fresh intent cannot manufacture absent wire connection evidence.
        fresh(); checkedBaseline(method,false,0,qualified.inputFunctions[0],0,qualified.inputFunctions[1]);
        auto unwired = supplied(method); unwired.availableInputs = qualified.availableInputs;
        assert(!installHomeQualification(unwired));
        // Renewing supplied qualification does not renew stale checked IO/config.
        fresh(); qualify(false,method); auto renewed = installed();
        advanceHardware(hardware.time + renewed.maximumAgeUs + 1); serviceApplication();
        renewed.qualifiedUs = hardware.time;
        assert(!installHomeQualification(renewed) && !sentCount());
    }
}
void switchFailuresAndInterruption() {
    for (const int method : {1,2,3,4,5,6,7,8,9,10,11,12,13,14,17,18,19,20,21,22,23,24,25,26,27,28,29,30}) for (unsigned scenario = 0; scenario < 11; ++scenario) {
        fresh(); qualify(true,method,1); const auto id = admit(method);
        if (scenario != 0) reply(id);
        if (scenario > 1) reply(id);
        if (scenario < 2) {
            waitTx(id);
            for (unsigned i = 0; i < 40000 && view(id).pending; ++i) step();
            const auto failed = copiedHome(id);
            assert(!view(id).pending && failed.uncertain &&
                (scenario ? failed.execution : failed.setupExecution) == ActionExecution::UNKNOWN);
            if (!scenario) assert(failed.execution == ActionExecution::NOT_TRANSMITTED);
        } else if (scenario == 2) {
            reply(id,words(0,4)); // Missing the checked logical-input word.
            // The real runner rejects the length before it becomes a core frame.
            const auto failed = copiedHome(id);
            assert(failed.outcome == ActionOutcome::TRANSPORT_ERROR && failed.failureEvidence.length == 9 &&
                failed.failureEvidence.transportDetail == static_cast<int32_t>(Rtu::Reason::LENGTH));
        } else if (scenario == 3) {
            reply(id,observed(0x40,1)); // Required physical input is normal; soft limit is a fault.
            assert(copiedHome(id).status.detail == static_cast<int32_t>(ESS::HomeError::DRIVE_FAULT));
        } else if (scenario == 7) {
            // Neither stale HOMED nor an unchanging required input proves a new home.
            reply(id,observed(6,1)); reply(id,observed(3,1));
            assert(view(id).pending && !copiedHome(id).homedLowObserved && !app->coordinateReference.nativeKnown);
            assert(revokeHomeQualification()); pump();
        } else if (scenario == 9) {
            reply(id,crc({1,6,0,0x27,0,16})); // Late trigger echo cannot satisfy a status poll.
            assert(copiedHome(id).outcome == ActionOutcome::TRANSPORT_ERROR);
        } else if (scenario == 10) {
            reply(id,observed(4,1,1));
            assert(copiedHome(id).status.detail == static_cast<int32_t>(ESS::HomeError::DRIVE_FAULT));
        } else if (scenario == 8) {
            waitTx(id); // Absent status samples time out; no replacement poll is replayed.
            for (unsigned i = 0; i < 40000 && view(id).pending; ++i) step();
            assert(copiedHome(id).outcome == ActionOutcome::TRANSPORT_ERROR);
        } else {
            reply(id,observed(4,1)); reply(id,observed(3,0)); waitTx(id);
            if (scenario == 4) {
                reply(id,words(0,1));
                assert(copiedHome(id).status.detail == static_cast<int32_t>(ESS::HomeError::ZERO_NOT_OBSERVED));
            } else if (scenario == 5) {
                assert(cancel(app,id) == Probe::Action::OK); reply(id,words(0,0));
                assert(copiedHome(id).outcome == ActionOutcome::CANCELLED && copiedHome(id).zeroEvidence.length == 9);
            } else {
                ActionRequest stop; stop.kind = ActionKind::STOP; stop.stop.behavior = StopBehavior::CONFIGURED_DECELERATION;
                uint32_t stopping = 0; assert(startAction(app,82,1,stop,stopping) == Probe::Action::OK);
                reply(id,words(0,0)); reply(stopping); reply(stopping,words(0,1));
                assert(!view(stopping).pending && view(id).interruptedByStop && copiedHome(id).zeroEvidence.length == 9);
            }
        }
        const auto result = copiedHome(id);
        assert(!view(id).pending && result.completion == ActionCompletion::NOT_OBSERVED && !app->coordinateReference.nativeKnown);
        const auto writes = sentCount(); pump(); assert(sentCount() == writes);
        // A late historical reply cannot promote this terminal record or emit a replay.
        scheduleReply(hardware.time + 1000,words(0,0)); pump();
        assert(copiedHome(id).outcome == result.outcome && sentCount() == writes);
    }
}
// H-01 through the application: terminals outside the method's path, on real readback.
void limitHomeToleratesOriginAndReportsStopInput() {
    const auto admitted = [](uint16_t second) {
        fresh(); command("@89 wiring x0 connected\n");
        checkedBaseline(17,true,0,3,0,second);
        auto qualification = supplied(17); qualification.availableInputs = 4; qualification.indexQualified = false;
        assert(installHomeQualification(qualification));
        const auto id = admit(17); reply(id); reply(id); return id;
    };
    auto id = admitted(1); // X1 is an assigned origin the path passes.
    reply(id,observed(4,2)); assert(view(id).pending);
    reply(id,observed(3,0)); assert(view(id).homeContext->phase == ESS::HomePhase::ZERO_CHECK);
    reply(id,words(0,0)); assert(copiedHome(id).state == ActionState::SUCCEEDED);
    id = admitted(5); // X1 is a stop input: it interrupts, and the host adds no stop of its own.
    reply(id,observed(4,2));
    const auto interrupted = copiedHome(id);
    assert(!view(id).pending && interrupted.state == ActionState::FAILED && interrupted.uncertain &&
        interrupted.status.detail == static_cast<int32_t>(ESS::HomeError::INPUT_REQUIRED));
    const auto writes = sentCount(); pump(); assert(sentCount() == writes);
}
void switchObservationBounds() {
    for (const int method : {3,4,5,6,7,8,9,10,11,12,13,14,19,20,21,22,23,24,25,26,27,28,29,30}) for (unsigned scenario = 0; scenario < 6; ++scenario) {
        const bool assisted = (method >= 7 && method <= 14) || (method >= 23 && method <= 30);
        const uint16_t level = scenario == 1 ? (assisted ? 3 : 1) : 0;
        fresh(); qualify(true,method,level);
        app->options.moveTimeoutMs = 2000; // Keeps the deadline scenarios below short.
        const auto id = admit(method);
        reply(id); reply(id);
        if (scenario < 2) {
            // Constant inactive or active samples can miss the source trajectory's
            // transitions. Status plus zero still meets the shared contract.
            reply(id,observed(4,level)); reply(id,observed(3,level)); reply(id,words(0,0));
            assert(copiedHome(id).completion == ActionCompletion::OBSERVED &&
                copiedHome(id).rawInputs == level && app->coordinateReference.nativeKnown);
        } else if (scenario == 4) {
            // HOMED without IN_POSITION completes: firmware 0x0029 ends a home this way
            // when IN_POSITION was clear at its start. Position zero is still required.
            reply(id,observed(4)); reply(id,observed(2)); reply(id,words(0,0));
            assert(copiedHome(id).completion == ActionCompletion::OBSERVED && app->coordinateReference.nativeKnown);
        } else {
            reply(id,observed(scenario == 2 ? 6 : scenario == 3 ? 1 : 4));
            // Once RUNNING is reported the slower polls outlast the deadline, so
            // only a search that never reports RUNNING can use all 64 polls.
            if (scenario == 3)
                for (unsigned poll = 1; poll < ESS::ACTION_MAX_POLLS && view(id).pending; ++poll) reply(id,observed(3));
            else serveUntilTerminal(id,observed(scenario == 5 ? 4 : 3));
            const auto result = copiedHome(id);
            assert(!view(id).pending && result.uncertain && !app->coordinateReference.nativeKnown && !result.zeroEvidence.length);
            if (scenario == 3) assert(result.outcome == ActionOutcome::OBSERVATION_LIMIT && result.polls == ESS::ACTION_MAX_POLLS);
            else assert(result.outcome == ActionOutcome::DEADLINE && result.polls < ESS::ACTION_MAX_POLLS);
            if (scenario == 2) assert(result.runningObserved && !result.homedLowObserved);
            if (scenario == 3) assert(!result.runningObserved && result.homedLowObserved);
        }
        const auto writes = sentCount(); pump(); assert(sentCount() == writes);
    }
}
void qualificationLifecycleAndBindings() {
    fresh(); ESS::HomePrerequisites missing; missing.qualifiedSearchSpeed = 999;
    bool valid = true;
    assert(!inspectHomeQualification(missing,valid) && missing.qualifiedSearchSpeed == 999 && valid);
    assert(!installHomeQualification(supplied()) && !sentCount());
    qualify(); const auto original = installed();
    // Staging overwrites stored method, rates and ramp, so they do not bind a candidate.
    for (unsigned word = 0; word < 4; ++word) {
        auto other = original;
        if (word == 0) other.qualifiedMethod = ESS::HomingMethod::METHOD_33;
        if (word == 1) ++other.qualifiedSearchSpeed;
        if (word == 2) ++other.qualifiedReturnSpeed;
        if (word == 3) ++other.qualifiedRampTime;
        assert(installHomeQualification(other) && !sentCount());
    }
    assert(installHomeQualification(original));
    for (unsigned fault = 0; fault < 13; ++fault) {
        auto changed = original;
        if (fault == 0) ++changed.target.address;
        if (fault == 1) ++changed.target.generation;
        if (fault == 2) ++changed.configurationGeneration;
        if (fault == 3) changed.auxiliary = static_cast<ESS::HomingAuxiliary>(6);
        if (fault == 4) changed.zeroOffsetQualified = false;
        if (fault == 5) changed.nativeRatesQualified = false;
        if (fault == 6) changed.readinessQualified = false;
        if (fault == 7) changed.qualifiedUs = hardware.time + 1;
        if (fault == 8) { changed.qualifiedUs = 1; changed.qualificationMaximumAgeUs = 1; }
        if (fault == 9) changed.inputFunctions[0] = 1;
        if (fault == 10) changed.inputPolarity = 1;
        if (fault == 11) changed.inputWiring[0] = InputWiring::UNKNOWN;
        if (fault == 12) changed.inputPolarity = 16;
        assert(!installHomeQualification(changed) && !sentCount());
        const auto kept = installed();
        assert(kept.qualifiedUs == original.qualifiedUs && kept.qualifiedMethod == original.qualifiedMethod &&
            kept.qualifiedSearchSpeed == original.qualifiedSearchSpeed && kept.inputPolarity == original.inputPolarity);
    }
    step(); auto replacement = original; replacement.qualifiedUs = hardware.time;
    assert(installHomeQualification(replacement));
    assert(installed().qualifiedUs == replacement.qualifiedUs && !sentCount());
    assert(revokeHomeQualification() && !sentCount());
    missing.qualifiedSearchSpeed = 999; valid = true;
    assert(!inspectHomeQualification(missing,valid) && missing.qualifiedSearchSpeed == 999 && valid);
    uint32_t unchanged = 77; assert(!submitHome(request(),unchanged) && unchanged == 77 && !sentCount());
    assert(installHomeQualification(replacement));
    // Fresh device readings do not renew the caller's original qualification.
    auto expiring = installed(); expiring.qualificationMaximumAgeUs = 200000;
    assert(installHomeQualification(expiring));
    command("@92 read state\n"); const uint32_t state = app->latestOperationId;
    readReply(state,words({0,1,0,0,0,0,0})); pump(64);
    assert(releaseOperation(state));
    advanceHardware(expiring.qualifiedUs + 200000); serviceApplication();
    const auto reads = sentCount();
    assert(!submitHome(request(),unchanged) && unchanged == 77 && sentCount() == reads);
    const auto expired = installed(false); assert(expired.qualifiedUs == expiring.qualifiedUs);
    fresh(); qualify(false,33); auto noIndex = installed(); noIndex.indexQualified = false;
    assert(!installHomeQualification(noIndex) && !sentCount());
}
void qualificationMappingAndLogicalInputs() {
    // Configuration polarity affects terminal interpretation at the drive;
    // INPUT_STATUS already contains the logical level and is never inverted.
    fresh(); checkedBaseline(35,false,1,0,1);
    // A blocked or configuring serial port refuses as busy before the facts are checked.
    auto unchecked = supplied(); unchecked.methodQualified = false;
    for (int port = 0; port < 2; ++port) {
        (port ? app->serial.configuring : app->serial.blocked) = true;
        const auto busy = installHomeQualification(unchecked);
        assert(busy.code == Err::INVALID_CONFIG && busy.detail == static_cast<int32_t>(Probe::Action::BUSY) &&
               !std::strcmp(busy.msg, "home qualification requires idle application") && !app->homePrerequisites.target.id);
        app->serial.blocked = app->serial.configuring = false;
    }
    const auto refused = installHomeQualification(unchecked);
    assert(refused.code == Err::INVALID_CONFIG && !refused.detail && !app->homePrerequisites.target.id);
    assert(installHomeQualification(supplied()));
    const auto id = admit();
    const auto before = copiedHome(id);
    assert(before.prerequisites.inputPolarity == 1 && before.prerequisites.rawInputs == 1);
    reply(id); reply(id); reply(id,observed(3,1)); reply(id,words(0,0));
    const auto completed = copiedHome(id);
    assert(completed.inputsObserved && completed.rawInputs == 1 && completed.completion == ActionCompletion::OBSERVED);
    // Qualification validates origin and both limit identities separately.
    // Function 3 is a physical negative-limit input, not
    // the distinct motion-status soft-limit fault bit.
    struct RequiredInput { int method; uint16_t function; uint8_t available; };
    const RequiredInput required[] = {{17,3,4},{19,1,1},{2,2,2}};
    for (const auto& mapping : required) for (const uint16_t function : {uint16_t(0),uint16_t(1),uint16_t(2),uint16_t(3),uint16_t(99)}) {
        fresh(); Probe::WiringRequest declaration; declaration.terminal = 0; declaration.state = InputWiring::CONNECTED;
        Probe::WiringSnapshot wiringState; assert(wiring(app,&declaration,wiringState) == Probe::Action::OK);
        checkedBaseline(mapping.method,false,1,function,1);
        auto candidate = supplied(mapping.method); candidate.availableInputs = mapping.available;
        const auto writes = hardware.writes;
        const auto accepted = installHomeQualification(candidate);
        assert(static_cast<bool>(accepted) == (function == mapping.function) && hardware.writes == writes);
        if (function == mapping.function) assert(installed().inputFunctions[0] == mapping.function);
        uint32_t operation = 77;
        const bool executable = function == mapping.function;
        assert(static_cast<bool>(submitHome(request(mapping.method),operation)) == executable && hardware.writes == writes);
        if (executable) {
            assert(operation != 77 && cancel(app,operation) == Probe::Action::OK);
            pump(); assert(hardware.writes == writes && releaseOperation(operation));
        } else assert(operation == 77);
    }
    fresh(); checkedBaseline(17,false,0,3,0); auto unconnected = supplied(17); unconnected.availableInputs = 4;
    assert(!installHomeQualification(unconnected));
}
void qualificationConsoleInspection() {
    fresh(); command("@60 home qualification\n");
    assert(Serial.output.find("\"present\":false") != std::string::npos && !sentCount());
    qualify(); command("@61 home qualification\n");
    assert(Serial.output.find("\"present\":true") != std::string::npos &&
        Serial.output.find("\"valid\":true") != std::string::npos &&
        Serial.output.find("\"method\":35") != std::string::npos && !sentCount());
    for (const char* invalid : {"@62 home qualification extra\n","@63 home qualify\n","@64 home qualification all\n"}) {
        command(invalid); assert(Serial.output.find("\"ok\":false") != std::string::npos && !sentCount());
    }
    assert(revokeHomeQualification()); command("@65 home qualification\n");
    assert(Serial.output.find("\"present\":false") != std::string::npos && !sentCount());
}
void revocationAndCancellationConserveEvidence() {
    // Pending, staging in flight, staged, trigger in flight, observing and
    // final zero in flight. The latter already consumed the future slot.
    for (const int method : {11,12,13,14,27,28,29,30,35})
        for (unsigned cancellation = 0; cancellation < 2; ++cancellation) for (unsigned phase = 0; phase < 6; ++phase) {
        fresh(); qualify(false,method); const auto witness = installed(); const auto id = admit(method);
        const auto admitted = copiedHome(id);
        assert(!installHomeQualification(witness));
        if (phase == 1) waitTx(id);
        if (phase >= 2) reply(id);
        if (phase == 3) waitTx(id);
        if (phase >= 4) reply(id);
        if (phase == 5) {
            if (method != 35) reply(id,observed(4));
            reply(id,observed(3)); waitTx(id);
        }
        const auto before = copiedHome(id);
        const auto writesBeforeReplacement = sentCount();
        auto replacement = witness; replacement.qualifiedUs = hardware.time;
        assert(!installHomeQualification(replacement) && sentCount() == writesBeforeReplacement);
        const auto afterReplacement = copiedHome(id);
        assert(afterReplacement.phase == before.phase && afterReplacement.step == before.step &&
            afterReplacement.prerequisites.qualifiedUs == admitted.prerequisites.qualifiedUs &&
            afterReplacement.prerequisites.qualifiedMethod == admitted.prerequisites.qualifiedMethod &&
            afterReplacement.prerequisites.configurationGeneration == admitted.prerequisites.configurationGeneration &&
            !afterReplacement.qualificationRevoked);
        if (cancellation) assert(cancel(app,id) == Probe::Action::OK);
        else assert(revokeHomeQualification());
        assert(copiedHome(id).qualificationRevoked);
        if (phase == 1 || phase == 3) reply(id);
        if (phase == 5) reply(id,words(0,0));
        pump(); const auto terminal = copiedHome(id);
        assert(!view(id).pending && terminal.outcome == ActionOutcome::CANCELLED &&
            terminal.completion == ActionCompletion::NOT_OBSERVED && !app->coordinateReference.nativeKnown);
        assert(terminal.prerequisites.qualifiedUs == admitted.prerequisites.qualifiedUs &&
            terminal.prerequisites.qualifiedMethod == admitted.prerequisites.qualifiedMethod &&
            terminal.prerequisites.configurationGeneration == admitted.prerequisites.configurationGeneration);
        assert(terminal.uncertain == (phase != 0));
        if (phase >= 2) assert(terminal.stagingEvidence.txAccepted && terminal.stagingEvidence.status);
        if (phase >= 4) assert(terminal.triggerEvidence.txAccepted && terminal.execution == ActionExecution::ACKNOWLEDGED);
        if (phase == 5) {
            assert(terminal.zeroEvidence.txAccepted && terminal.zeroEvidence.length == 9 && terminal.zeroEvidence.status);
            assert(terminal.completionEvidence.length == before.completionEvidence.length);
        }
        AxisReference reference; reference.nativePosition = 999;
        assert(!ESS::getHomeReference(terminal,hardware.time,1000000,reference) && reference.nativePosition == 999);
        const auto writes = sentCount(); pump(); assert(sentCount() == writes);
        if (phase >= 3) {
            ActionRequest stop; stop.kind = ActionKind::STOP; stop.stop.behavior = StopBehavior::CONFIGURED_DECELERATION;
            uint32_t stopping = 0; assert(startAction(app,99,1,stop,stopping) == Probe::Action::OK);
            reply(stopping); reply(stopping,words(0,1));
            assert(!view(stopping).pending && !axisReserved(*app,1));
            assert(copiedHome(id).outcome == ActionOutcome::CANCELLED);
        }
        assert(releaseOperation(id)); ESS::HomeContext unchanged; unchanged.operationId = 777;
        assert(!copyHomeResult(id,unchanged) && unchanged.operationId == 777);
    }
}
void homeStagingCancelsEarlierGenerationStateRead() {
    fresh(); qualify(false,33);
    const auto id = admit(33);
    uint32_t state = 0;
    assert(submitRead(1,ESS::ReadKind::STATE,state));
    assert(view(state).pending && !sentCount());
    waitTx(id);
    pump(64);
    ESS::ReadContext stale;
    assert(copyReadResult(state,stale) && stale.outcome == ReadOutcome::CANCELLED);
    assert(sentCount() == 1 && releaseOperation(state));

    // The cancelled observation says nothing about the home. Keep its own result.
    reply(id); reply(id);
    reply(id,observed(4)); reply(id,observed(3)); reply(id,words(0,0));
    const auto result = copiedHome(id);
    assert(result.execution == ActionExecution::ACKNOWLEDGED && result.runningObserved);
    assert(result.completion == ActionCompletion::OBSERVED && sentCount() == 5);
}
void queuedReadContradictionPreventsTrigger() {
    for (const uint16_t flags : {uint16_t(4),uint16_t(16),uint16_t(32),uint16_t(64)}) {
        fresh(); qualify(); const auto id = admit(); waitTx(id);
        // Staging has already consumed the future slot, but its ACK has not
        // arrived. This independent state read is queued before the trigger.
        ESS::HomePrerequisites output; bool valid = true;
        assert(!inspectHomeQualification(output,valid));
        command("@55 read state\n"); const auto state = app->latestOperationId;
        assert(state != id && view(state).typedRead);
        reply(id);
        readReply(state,words({0,flags,0,0,0,0,0})); pump(1);
        const auto result = copiedHome(id);
        assert(!view(id).pending && result.qualificationRevoked && result.outcome == ActionOutcome::CANCELLED);
        assert(result.stagingEvidence.txAccepted && result.setupExecution == ActionExecution::ACKNOWLEDGED);
        assert(!result.triggerEvidence.txAccepted && result.execution == ActionExecution::NOT_TRANSMITTED);
        assert(!app->coordinateReference.nativeKnown && sentCount() == 2);
    }
}
void stopPulseBetweenHomePolls() {
    for (int method : {33,34}) {
        fresh(); command("@89 wiring x3 connected\n");
        checkedBaseline(method,true,0,0,0,0,5);
        assert(installHomeQualification(supplied(method)));
        const auto id = admit(method);
        reply(id); reply(id); reply(id,observed(4)); reply(id,observed(4));
        // X3 stops the simulated search during the slow poll interval.
        // No extra state read sees the 200 ms pulse. HOMED stays low.
        const auto before = hardware.writes;
        const auto start = hardware.time + 10000;
        assert(start + 200000 < copiedHome(id).eligibleUs);
        advanceHardware(start); serviceApplication();
        advanceHardware(start + 200000); serviceApplication();
        assert(hardware.writes == before);
        serveUntilTerminal(id,observed(1));
        const auto result = copiedHome(id);
        assert(result.outcome == ActionOutcome::DEADLINE && result.uncertain && !result.qualificationRevoked);
        assert(result.runningObserved && result.homedLowObserved && result.inputsObserved && !result.rawInputs);
        assert(result.completion == ActionCompletion::NOT_OBSERVED && !result.zeroEvidence.length);
        assert(!app->coordinateReference.nativeKnown && axisReserved(*app,1));
        ActionRequest stop; stop.kind = ActionKind::STOP;
        stop.stop.behavior = StopBehavior::CONFIGURED_DECELERATION;
        uint32_t stopping = 0;
        assert(startAction(app,82,1,stop,stopping) == Probe::Action::OK);
        reply(stopping); reply(stopping,words(0,1));
        assert(view(stopping).actionContext->outcome == ActionOutcome::OBSERVED && !axisReserved(*app,1));
        assert(!app->coordinateReference.nativeKnown && copiedHome(id).outcome == result.outcome);
    }
}
void movingMethodsAndInsufficientObservations() {
    for (const int method : {33,34}) {
        fresh(); qualify(false,method); const auto id = admit(method);
        reply(id); reply(id); reply(id,observed(4));
        assert(copiedHome(id).runningObserved && copiedHome(id).homedLowObserved);
        reply(id,observed(3)); reply(id,words(0,0));
        assert(copiedHome(id).completion == ActionCompletion::OBSERVED && app->coordinateReference.nativeKnown);
        assert(copiedHome(id).inputsObserved && !copiedHome(id).rawInputs);
    }
    for (const bool missingLow : {false,true}) {
        fresh(); qualify(missingLow,33); const auto id = admit(33); reply(id); reply(id);
        if (missingLow) reply(id,observed(6));
        reply(id,observed(3));
        assert(view(id).pending && !app->coordinateReference.nativeKnown);
        assert(missingLow ? !copiedHome(id).homedLowObserved : !copiedHome(id).runningObserved);
        assert(revokeHomeQualification()); pump();
        assert(copiedHome(id).outcome == ActionOutcome::CANCELLED && copiedHome(id).uncertain);
    }
    for (unsigned malformed = 0; malformed < 4; ++malformed) {
        fresh(); qualify(); const auto id = admit(); reply(id); reply(id);
        auto frame = observed(3);
        if (malformed == 0) frame = words(0,3); // Missing the required logical-input word.
        if (malformed == 1) frame.back() ^= 1;
        if (malformed == 2) frame = crc({1,6,0,0x27,0,16}); // Late trigger ACK cannot be a status poll.
        if (malformed == 3) frame = observed(3,0,1);
        reply(id,frame);
        assert(!view(id).pending && copiedHome(id).completion == ActionCompletion::NOT_OBSERVED && copiedHome(id).uncertain);
        assert(!app->coordinateReference.nativeKnown); const auto writes = sentCount(); pump(); assert(sentCount() == writes);
    }
    fresh(); qualify(); const auto staging = admit(); waitTx(staging);
    for (unsigned i = 0; i < 40000 && view(staging).pending; ++i) step();
    assert(!view(staging).pending && copiedHome(staging).setupExecution == ActionExecution::UNKNOWN &&
        copiedHome(staging).execution == ActionExecution::NOT_TRANSMITTED && copiedHome(staging).uncertain);
    const auto writes = sentCount(); pump(); assert(sentCount() == writes && !app->coordinateReference.nativeKnown);
}
void unknownMotionCannotEstablishReference() {
    for (const int method : {33,34,35}) {
        fresh(); qualify(false,method); const auto witness = installed();
        command("@92 read state\n"); const uint32_t state = app->latestOperationId;
        readReply(state,words({0,0x8001,0,0,0,0,0}));
        pump(64); assert(releaseOperation(state));
        const auto before = sentCount(); uint32_t unchanged = 77;
        assert(!installHomeQualification(witness) && !submitHome(request(method),unchanged) &&
            unchanged == 77 && sentCount() == before);
        for (const uint16_t flags : {uint16_t(0x8000), uint16_t(0x8004), uint16_t(0x8003)}) {
            fresh(); qualify(true,method); const auto id = admit(method); reply(id); reply(id);
            if (flags == 0x8004) reply(id,observed(1));
            if (flags == 0x8003) reply(id,observed(method == 35 ? 1 : 4));
            const auto prior = copiedHome(id); reply(id,observed(flags));
            const auto result = copiedHome(id);
            assert(!view(id).pending && result.outcome == ActionOutcome::REPLY_ERROR &&
                result.status.code == Err::ILLEGAL_VALUE && result.status.detail == static_cast<int32_t>(ESS::HomeError::READINESS));
            assert(result.rawMotion == flags && result.observationKnown && result.inputsObserved &&
                result.uncertain && result.homedLowObserved == prior.homedLowObserved &&
                result.runningObserved == prior.runningObserved && result.completion == ActionCompletion::NOT_OBSERVED &&
                !result.completionEvidence.length && !result.zeroEvidence.length);
            assert(result.failureEvidence.status && result.failureEvidence.length == 11 &&
                result.failureEvidence.raw[5] == 0x80 && result.failureEvidence.raw[6] == uint8_t(flags) &&
                !app->coordinateReference.nativeKnown && !app->axis.originKnown);
            AxisReference reference; reference.nativePosition = 123;
            assert(!ESS::getHomeReference(result,hardware.time,0,reference) && reference.nativePosition == 123);
            const auto writes = sentCount(); pump(); assert(sentCount() == writes);
        }
    }
}
void productionAndFixtureGates() {
    fresh(); uint32_t unchanged = 77;
    assert(host(app).startHome(app,1,1,request(),unchanged) != Probe::Action::OK);
    assert(unchanged == 77 && !sentCount() && !axisReserved(*app,1));
    qualify();
    for (unsigned parameter = 0; parameter < 4; ++parameter) {
        auto mismatch = request();
        if (parameter == 0) mismatch.method = ESS::HomingMethod::METHOD_33;
        if (parameter == 1) mismatch.searchSpeed = 61;
        if (parameter == 2) mismatch.returnSpeed = 31;
        if (parameter == 3) mismatch.rampTime = 101;
        assert(host(app).startHome(app,2,1,mismatch,unchanged) == Probe::Action::INVALID);
        assert(unchanged == 77 && !sentCount() && !app->owner.pending() && !axisReserved(*app,1));
    }
    for (int method : {-4,-3,-2,-1,0,15,16,31,32,36}) {
        const auto expected = method < 0 ? Probe::Action::UNRESOLVED : Probe::Action::INVALID;
        assert(host(app).startHome(app,2,1,request(method),unchanged) == expected);
        assert(unchanged == 77 && !sentCount() && !app->owner.pending());
        const std::string command = "@" + std::to_string(method + 100) + " home " + std::to_string(method) + " 60 30 100 zero\n";
        Serial.input = command; Serial.output.clear(); pump();
        const char* disposition = expected == Probe::Action::INVALID ? "invalid" : "unresolved";
        assert(Serial.input.empty() && Serial.output.find(std::string("\"result\":\"") + disposition + "\"") != std::string::npos);
        assert(!sentCount() && !app->owner.pending() && !axisReserved(*app,1));
    }
    auto r = request(); r.offset = 1;
    assert(host(app).startHome(app,4,1,r,unchanged) == Probe::Action::UNRESOLVED);
    assert(unchanged == 77 && !sentCount());
    // The invalid console cases above advance the fixture clock past the
    // readiness age; establish fresh simulated evidence for this reuse case.
    qualify(); auto mismatch = request(); mismatch.searchSpeed = 61;
    const auto next = app->nextOperationId;
    assert(startHome(app, 5, 1, mismatch, unchanged) == Probe::Action::INVALID);
    assert(unchanged == 77 && app->nextOperationId == next);
    assert(app->records[0].kind == App::OperationKind::EMPTY && !app->records[0].operationId);
    const auto reused = app->nextOperationId;
    for (const char value : std::string("@5 home 35 60 30 100 zero\n")) app->console.feed(value);
    assert(app->latestOperationId == reused);
    assert(findRecord(*app, reused) == &app->records[0] && app->records[0].kind == App::OperationKind::HOME);
    assert(cancel(app, reused) == Probe::Action::OK); pump();
    assert(!view(reused).pending && !sentCount() && !axisReserved(*app, 1));
    assert(release(app, reused) == Probe::Action::OK && app->records[0].kind == App::OperationKind::EMPTY);
}
void completeAndInvalidateReference() {
    fresh(); qualify(); const uint32_t generation = app->axis.generation; const auto id = admit();
    reply(id); assert(hardware.tx.size() == 21 && hardware.tx[3] == 0x31 && hardware.tx[5] == 6);
    assert(!copiedHome(id).qualificationRevoked);
    assert(!app->axis.originKnown && app->axis.generation == generation + 1);
    assert(view(id).homeContext->request.configurationGeneration == generation);
    reply(id); assert(hardware.tx[3] == 0x27 && hardware.tx[5] == 16);
    reply(id, observed(3)); assert(view(id).pending && !app->coordinateReference.nativeKnown);
    reply(id, words(0,0));
    assert(!view(id).pending && view(id).homeContext->completion == ActionCompletion::OBSERVED);
    assert(!axisReserved(*app,1) && app->coordinateReference.nativeKnown && app->coordinateReference.nativePosition == 0);
    assert(app->coordinateReference.configurationGeneration == app->axis.generation && !app->axis.originKnown);
    assert(view(id).homeContext->request.configurationGeneration == generation);
}
void oldFlagsAndPartialSetup() {
    fresh(); qualify(true); auto id = admit(); reply(id); reply(id);
    reply(id,observed(3)); assert(view(id).pending && !view(id).homeContext->homedLowObserved);
    assert(!app->coordinateReference.nativeKnown);
    assert(cancel(app,id) == Probe::Action::OK); pump();
    assert(!view(id).pending && view(id).homeContext->uncertain && axisReserved(*app,1));
    const auto writes = sentCount(); pump(); assert(sentCount() == writes);
    fresh(); qualify(); id = admit(); reply(id,crc({1,0x90,3}));
    assert(!view(id).pending && view(id).homeContext->setupExecution == ActionExecution::REJECTED);
    assert(view(id).homeContext->uncertain && view(id).homeContext->execution == ActionExecution::NOT_TRANSMITTED && axisReserved(*app,1));
    assert(sentCount() == 1 && !app->axis.originKnown && !app->coordinateReference.nativeKnown);
    fresh(); qualify(); id = admit(); reply(id); waitTx(id);
    for (unsigned i = 0; i < 40000 && view(id).pending; ++i) step();
    assert(!view(id).pending && view(id).homeContext->execution == ActionExecution::UNKNOWN && app->owner.needsRecovery());
    const auto sent = sentCount(); pump(); assert(sentCount() == sent && axisReserved(*app,1));
    fresh(); qualify(); id = admit(); reply(id); reply(id); reply(id,observed(4));
    assert(!view(id).pending && view(id).homeContext->outcome == ActionOutcome::REPLY_ERROR);
    assert(!app->coordinateReference.nativeKnown && view(id).homeContext->uncertain && axisReserved(*app,1));
    const auto unexpected = sentCount(); pump(); assert(sentCount() == unexpected);
}
uint32_t unconfirmedHome(int method, bool console = false) {
    uint32_t id = 0;
    if (console) {
        command("@860 home " + std::to_string(method) + " 60 30 100 zero\n");
        id = app->latestOperationId;
    } else id = admit(method);
    reply(id);
    // Simulated topology cannot establish whether an FC06 echo is the drive.
    // The real owner still validates and settles the complete transaction.
    writeResponseConfirmed = false; reply(id); writeResponseConfirmed = true;
    const auto current = console ? *view(id).homeContext : copiedHome(id);
    assert(view(id).pending && current.execution == ActionExecution::UNKNOWN &&
        current.phase == ESS::HomePhase::OBSERVING && sentCount() == 2);
    assert(!app->owner.needsRecovery() && !app->coordinateReference.nativeKnown);
    return id;
}
void unconfirmedHomeObservation(bool emit = false) {
    for (const int method : {33,34,35}) for (const bool console : {false,true}) {
        fresh(); qualify(false,method); const auto id = unconfirmedHome(method,console);
        const auto trigger = view(id).homeContext->triggerEvidence;
        if (method != 35) reply(id,observed(4));
        reply(id,observed(3)); reply(id,words(0,0));
        const auto result = console ? *view(id).homeContext : copiedHome(id);
        assert(!view(id).pending && result.state == ActionState::FAILED && result.uncertain &&
            result.outcome == ActionOutcome::UNCONFIRMED_RESPONSE && result.execution == ActionExecution::UNKNOWN &&
            result.completion == ActionCompletion::OBSERVED && !app->coordinateReference.nativeKnown && axisReserved(*app,1));
        checkSameActionEvidence(trigger,result.triggerEvidence);
        checkSameActionEvidence(trigger,result.failureEvidence);
        assert(sentCount() == (method == 35 ? 4U : 5U));
        const auto sent = sentCount(); pump(); assert(sentCount() == sent);
        if (emit) emitRetainedResult(id);
    }
    if (emit) return;
    for (unsigned fault = 0; fault < 7; ++fault) {
        const int method = fault == 1 ? 33 : 35;
        fresh(); qualify(fault == 0,method); const auto id = unconfirmedHome(method);
        uint32_t stopping = 0;
        if (fault < 2) serveUntilTerminal(id,observed(3)); // Stale high / missing RUNNING.
        else if (fault == 2) reply(id,observed(4)); // Method 35 cannot report motion.
        else {
            reply(id,observed(3)); waitTx(id);
            if (fault == 4) assert(revokeHomeQualification());
            if (fault == 5) assert(cancel(app,id) == Probe::Action::OK);
            if (fault == 6) {
                StopPolicy policy; policy.behavior = StopBehavior::CONFIGURED_DECELERATION;
                assert(submitStop(1,policy,stopping));
            }
            reply(id,words(0,fault == 3 ? 1 : 0)); pump();
        }
        const auto result = copiedHome(id);
        assert(!view(id).pending && result.state == ActionState::FAILED && result.uncertain &&
            result.execution == ActionExecution::UNKNOWN && result.completion == ActionCompletion::NOT_OBSERVED &&
            !app->coordinateReference.nativeKnown && result.failureEvidence.step >= 2);
        if (fault >= 4) assert(result.outcome == ActionOutcome::CANCELLED);
        if (fault == 4 || fault == 6) assert(result.qualificationRevoked && result.zeroEvidence.length == 9);
        if (stopping) {
            reply(stopping); reply(stopping,words(0,1));
            assert(!view(stopping).pending && copiedHome(id).uncertain);
        }
        const auto sent = sentCount(); pump(); assert(sentCount() == sent);
    }
}
void stopAtBoundariesAndUnsentExpiry() {
    // Pending, staging in flight, staged, trigger in flight, observing,
    // final-zero pending and final-zero in flight all share urgent-stop policy.
    for (const int method : {11,12,13,14,27,28,29,30,35}) for (unsigned phase = 0; phase < 7; ++phase) {
        fresh(); qualify(false,method); const auto id = admit(method);
        if (phase == 1) waitTx(id);
        if (phase >= 2) reply(id);
        if (phase == 3) waitTx(id);
        if (phase >= 4) reply(id);
        if (phase >= 5) {
            if (method != 35) reply(id,observed(4));
            reply(id,observed(3));
        }
        if (phase == 6) waitTx(id);
        ActionRequest stop; stop.kind = ActionKind::STOP;
        stop.stop.behavior = StopBehavior::CONFIGURED_DECELERATION; uint32_t stopping = 0;
        assert(host(app).startAction(app,50,1,stop,stopping) == Probe::Action::OK);
        if (phase == 1 || phase == 3) reply(id);
        if (phase == 6) reply(id, words(0,0));
        pump(); assert(!view(id).pending && view(id).interruptedByStop);
        assert(!app->coordinateReference.nativeKnown);
        reply(stopping); reply(stopping,words(0,1));
        assert(!view(stopping).pending && !axisReserved(*app,1));
        assert(view(id).homeContext->completion == ActionCompletion::NOT_OBSERVED && view(id).homeContext->qualificationRevoked);
        if (phase == 1) assert(view(id).homeContext->setupExecution == ActionExecution::ACKNOWLEDGED &&
            view(id).homeContext->execution == ActionExecution::NOT_TRANSMITTED);
        if (phase == 3) assert(view(id).homeContext->execution == ActionExecution::ACKNOWLEDGED);
        if (phase == 6) assert(view(id).homeContext->zeroEvidence.length == 9 && view(id).homeContext->zeroEvidence.status);
        const auto terminal = copiedHome(id); const auto writes = sentCount();
        scheduleReply(hardware.time + 1000,words(0,0)); pump();
        assert(copiedHome(id).outcome == terminal.outcome && sentCount() == writes);
    }
    fresh(); qualify(); auto shortAge = installed(); shortAge.maximumAgeUs = 1000000;
    assert(installHomeQualification(shortAge)); const auto id = admit();
    const auto cap = view(id).homeContext->prerequisites.observedUs + 1000000;
    advanceHardware(cap + 1000); serviceApplication(); pump();
    assert(!view(id).pending && !sentCount() && !axisReserved(*app,1));
    assert(view(id).homeContext->status.detail == static_cast<int32_t>(ESS::HomeError::QUALIFICATION_REVOKED));
    fresh(); qualify(); const auto changed = admit(); reply(changed);
    invalidateAxis(*app); pump();
    assert(!view(changed).pending && view(changed).homeContext->outcome == ActionOutcome::CANCELLED && sentCount() == 1);
    assert(!app->coordinateReference.nativeKnown && view(changed).homeContext->uncertain);
    fresh(); app->axis.generation = UINT32_MAX; qualify();
    const auto exhausted = admit(); reply(exhausted); pump();
    assert(!view(exhausted).pending && app->axis.generation == 0 && sentCount() == 1);
    assert(view(exhausted).homeContext->outcome == ActionOutcome::CANCELLED);
    assert(!app->coordinateReference.nativeKnown && view(exhausted).homeContext->uncertain);
}

void orderedSharedMotionCachePreservesNewHomeReference() {
    // Each cache value represents a separately checked shared read. Exercise
    // the actual application loop's ordering against correlated home evidence.
    for (unsigned scenario = 0; scenario < 5; ++scenario) {
        fresh(); qualify(false,33);
        const auto id = admit(33); reply(id); reply(id); reply(id,observed(4));
        auto& motion = app->stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::MOTION)];
        motion.valid = true; motion.value.target = app->axis.target; motion.value.rawAlarm = 0;
        const bool released = scenario >= 3;
        motion.value.rawMotion = released ? 16 : 4;
        motion.value.running = !released; motion.value.released = released;
        motion.value.enabled = !released; motion.value.alarmFlag = motion.value.inPosition = false;
        motion.observedEarliestUs = motion.observedLatestUs = hardware.time;
        const uint64_t oldLatest = motion.observedLatestUs;
        if (released) {
            // A newly checked release contradicts the active home itself;
            // retaining a newer zero reference cannot override that fact.
            pump(); assert(!view(id).pending && copiedHome(id).qualificationRevoked);
            assert(copiedHome(id).outcome == ActionOutcome::CANCELLED && !app->coordinateReference.nativeKnown);
            continue;
        }
        reply(id,observed(3));
        const uint64_t stationary = view(id).homeContext->completionObservedUs;
        assert(oldLatest < stationary);
        // Equal bounds overlap the new conservative witness; newer values
        // remain evidence of external activity/release after the reference.
        if (scenario == 1 || scenario == 4)
            motion.observedEarliestUs = motion.observedLatestUs = stationary;
        if (scenario == 2)
            motion.observedEarliestUs = motion.observedLatestUs = hardware.time;
        reply(id,words(0,0));
        assert(!view(id).pending && view(id).homeContext->state == ActionState::SUCCEEDED);
        const bool definitelyOlder = scenario == 0 || scenario == 3;
        assert(app->coordinateReference.nativeKnown == definitelyOlder);
        assert(!app->axis.originKnown);
        if (definitelyOlder) {
            assert(app->coordinateReference.observedUs == stationary);
            const auto reference = axisReference(*app);
            assert(reference.nativeKnown && !reference.stationary);
            const unsigned writes = sentCount();
            assert(!setAxisOrigin(app->axis,0,reference));
            assert(!app->axis.originKnown && sentCount() == writes);
        }
    }
    // An origin without a newer native witness still uses the cached external
    // activity rule. Old timestamps alone do not grant coordinate authority.
    fresh(); qualify(); assert(app->axis.originKnown && !app->coordinateReference.nativeKnown);
    auto& motion = app->stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::MOTION)];
    motion.value.running = true; motion.value.rawMotion = 4;
    step(); assert(!app->axis.originKnown && !app->coordinateReference.nativeKnown);
}
void refreshState(uint16_t position) {
    uint32_t id = 0;
    assert(startTypedRead(app,88,1,ESS::ReadKind::STATE,id,false) == Probe::Action::OK);
    const std::vector<uint8_t> responses[] = {
        crc({1,3,14,0,0,0,3,0,0,0,0,0,0,static_cast<uint8_t>(position >> 8),static_cast<uint8_t>(position),0,0}) // One 0x0006/7 reply.
    };
    for (const auto& response : responses) {
        const auto token = findRecord(*app,id)->read.step;
        waitTx(id);
        scheduleReply(std::max(hardware.writeStarted + hardware.tx.size()*87 + 1000, hardware.time + 1000), response);
        for (unsigned i = 0; i < 25000 && view(id).pending && findRecord(*app,id)->read.step == token; ++i) step();
        assert(!view(id).pending || findRecord(*app,id)->read.step != token);
    }
    assert(!view(id).pending);
}
void feedbackAfterHomeUsesTheNewZeroWitness() {
    for (unsigned scenario = 0; scenario < 5; ++scenario) {
        fresh(); qualify();
        app->configuration.algorithmKnown = true;
        app->configuration.wordOrderKnown = scenario < 3;
        app->configuration.wordOrder = ESS::WordOrder::HIGH_WORD_FIRST;
        app->configuration.algorithm = ESS::ControlAlgorithm::ALGORITHM_1;
        auto& historical = app->stateCache.blocks[2];
        historical.valid = true; historical.value.target = app->axis.target;
        historical.value.pairKnown = true; historical.value.rawPosition = 123;
        historical.value.rawPositionWords[1] = 123;
        historical.value.configOperationId = app->configuration.operationId;
        historical.observedEarliestUs = historical.observedLatestUs = hardware.time;
        const auto id = admit(); reply(id); reply(id); reply(id,observed(3)); reply(id,words(0,0));
        assert(app->coordinateReference.nativeKnown && historical.invalidatedUs);
        const auto generation = app->axis.generation;
        // A new zero matches the correlated home witness even though the older,
        // invalidated feedback reports a different position. A first new nonzero
        // or a later change from fresh zero must invalidate that witness.
        const bool firstNonzero = scenario == 2 || scenario == 4;
        refreshState(firstNonzero ? 1 : 0);
        assert(app->coordinateReference.nativeKnown == !firstNonzero);
        assert(app->axis.generation == generation + (firstNonzero ? 1U : 0U));
        assert(app->stateCache.blocks[2].value.pairKnown == (scenario < 3));
        if (scenario == 1 || scenario == 3) {
            refreshState(1);
            assert(!app->coordinateReference.nativeKnown && app->axis.generation == generation + 1);
        }
        assert(!app->axis.originKnown);
    }
}
const std::vector<uint8_t> HOME_PARAMETERS = {1,3,14,0,7,0,24,0,60,0,30,0,100,0x12,0x34,0xAB,0xCD,0xEE,0x29};
const std::vector<uint8_t> HOME_ZERO = {1,3,14,0,7,0,35,0,60,0,30,0,100,0,0,0,0,0xCE,0x1E};
uint32_t parameterRead() {
    uint32_t id = 0; assert(submitHomingParameterRead(id));
    assert(id && view(id).pending && view(id).typedRead); return id;
}
void parameterReply(uint32_t id, const std::vector<uint8_t>& bytes = HOME_PARAMETERS) {
    waitTx(id);
    const std::vector<uint8_t> expected = {1,3,0,0x30,0,7,4,7};
    assert(hardware.tx == expected);
    scheduleReply(std::max(hardware.writeStarted+8*87+1000,hardware.time+1000),bytes);
    for (unsigned i=0;i<25000 && view(id).pending;++i) step();
    assert(!view(id).pending); pump();
}
void command(const std::string& text) {
    Serial.input = text; Serial.output.clear();
    for (unsigned i=0;i<500 && !Serial.input.empty();++i) step();
    assert(Serial.input.empty()); pump(64);
}
void parameterReadApplicationPath() {
    fresh(); uint32_t unchanged = 77;
    app->discovery.owned = true;
    assert(!submitHomingParameterRead(unchanged) && unchanged == 77 && !sentCount());
    app->discovery.owned = false;
    assert(typedRead(app,1,2,ESS::ReadKind::HOMING_PARAMETERS,unchanged) == Probe::Action::INVALID);
    assert(unchanged == 77 && !sentCount());
    const auto generation = app->axis.generation;
    const auto id = parameterRead(); ESS::ReadContext copied;
    ESS::HomeContext wrongKind; wrongKind.operationId = 777;
    assert(!copyHomeResult(id,wrongKind) && wrongKind.operationId == 777);
    assert(copyReadResult(id,copied) && copied.state == ReadState::ACTIVE && !releaseOperation(id));
    ESS::HomingParametersObservation out; out.rawMethod = 999;
    assert(!ESS::getHomingParameters(copied,out) && out.rawMethod == 999);
    parameterReply(id);
    assert(copyReadResult(id,copied) && ESS::getHomingParameters(copied,out));
    assert(out.rawAuxiliary == 7 && out.rawMethod == 24 && out.rawSearchSpeed == 60 && out.rawReturnSpeed == 30 && out.rawRampTime == 100);
    assert(out.rawOffsetWords[0] == 0x1234 && out.rawOffsetWords[1] == 0xABCD && out.provenance.length == 19);
    assert(out.methodKnown && out.methodSupport == ESS::HomeSupport::IMPLEMENTED && out.configurationGeneration == generation);
    assert(sentCount() == 1 && app->homingParameters.operationId == id && !app->homePrerequisites.methodQualified &&
        !app->homePrerequisites.auxiliaryQualified && !app->homePrerequisites.zeroOffsetQualified && !app->coordinateReference.nativeKnown);
    command("status\n"); pump(); assert(copyReadResult(id,copied));
    assert(releaseOperation(id)); copied.operationId = 999;
    assert(!copyReadResult(id,copied) && copied.operationId == 999 && !releaseOperation(id));
    const auto again = parameterRead(); parameterReply(again,HOME_ZERO);
    assert(sentCount() == 2 && again != id && !app->homePrerequisites.methodQualified);
    assert(host(app).startHome(app,1,1,request(),unchanged) != Probe::Action::OK && unchanged == 77 && sentCount() == 2);
    assert(releaseOperation(again));
    qualify(); command("@30 home 35 60 30 100 zero\n"); const auto home = app->latestOperationId;
    assert(!copyReadResult(home,copied) && copied.operationId == 999);
    assert(cancel(app,home) == Probe::Action::OK); pump(); assert(releaseOperation(home));
}
void parameterReadQualificationAndHistory() {
    fresh(); qualify(); const auto original = installed();
    const auto origin = app->axis.originNative; const auto generation = app->axis.generation;
    const auto id = parameterRead(); parameterReply(id,HOME_ZERO);
    assert(app->homePrerequisites.methodQualified && app->homePrerequisites.nativeRatesQualified &&
        app->homePrerequisites.nativeRampQualified && app->homePrerequisites.zeroOffsetQualified &&
        app->homePrerequisites.auxiliaryQualified && app->homePrerequisites.readinessQualified);
    const auto changed = parameterRead();
    parameterReply(changed,{1,3,14,0xFF,0xFF,0xFF,0xFC,0xF1,0x23,0xE2,0x34,0xD3,0x45,0xC4,0x56,0xB5,0x67,0x38,1});
    const auto p = installed(false);
    assert(!p.methodQualified && !p.nativeRatesQualified && !p.nativeRampQualified && !p.zeroOffsetQualified &&
        !p.auxiliaryQualified && !p.readinessQualified && !p.referenceSemanticsQualified);
    assert(p.qualifiedMethod == original.qualifiedMethod && p.qualifiedSearchSpeed == original.qualifiedSearchSpeed &&
        p.qualifiedReturnSpeed == original.qualifiedReturnSpeed && p.qualifiedRampTime == original.qualifiedRampTime &&
        p.observedUs == original.observedUs && p.auxiliary == original.auxiliary);
    assert(app->axis.generation == generation && app->axis.originKnown && app->axis.originNative == origin);
    assert(!app->coordinateReference.nativeKnown && sentCount() == 2);
    for (unsigned stale=0;stale<3;++stale) {
        fresh(); const auto historical = parameterRead(); const auto admittedGeneration = app->axis.generation;
        if (stale == 0) ++app->axis.generation;
        else if (stale == 1) ++app->bindingGeneration;
        else { app->homingParameters.operationId = historical+1; app->homingParameters.rawMethod = 321; }
        parameterReply(historical);
        ESS::ReadContext copy; ESS::HomingParametersObservation result;
        assert(copyReadResult(historical,copy) && ESS::getHomingParameters(copy,result));
        assert(result.configurationGeneration == admittedGeneration && result.rawOffsetWords[1] == 0xABCD);
        assert(app->homingParameters.operationId == (stale == 2 ? historical+1 : 0));
        if (stale == 2) assert(app->homingParameters.rawMethod == 321);
    }
}
void settingsAndDelayedParameterReads(bool emit = false) {
    for (const bool auxiliary : {false,true}) for (const bool homingRead : {false,true}) {
        fresh(); qualify();
        const auto qualification = installed(); const auto generation = app->axis.generation;
        const auto oldParameters = app->homingParameters.operationId;
        uint32_t historical = 0;
        assert(homingRead ? submitHomingParameterRead(historical) : submitVelocityParameterRead(historical));
        const auto oldRequest = findRecord(*app,historical)->requestId;
        const auto response = homingRead ? words({7,35,60,30,100,0,0}) : words({60,100,100});
        const auto readDeadline = view(historical).typedRead->deadlineUs;
        ownerReply(historical,response); // Complete, but not yet published by advanceReads.
        assert(view(historical).pending && app->owner.result(oldRequest));
        uint32_t settingId = 0;
        assert(auxiliary ? submitHomingAuxiliary(ESS::HomingAuxiliary::KEEP_POSITION_SET_ZERO,settingId) :
                           submitPositionStartSpeed(30,settingId));
        ESS::DriverContext before; assert(copySettingsResult(settingId,before));
        const auto writes = sentCount(); uint32_t unchanged = 77;
        assert(!submitHome(request(),unchanged) && unchanged == 77);
        assert(!(auxiliary ? submitPositionStartSpeed(40,unchanged) :
                             submitHomingAuxiliary(ESS::HomingAuxiliary::KEEP_POSITION_SET_ZERO,unchanged)) && unchanged == 77);
        ESS::DriverContext after; assert(copySettingsResult(settingId,after));
        assert(after.deadlineUs == before.deadlineUs && after.request.positionStartSpeed == before.request.positionStartSpeed &&
            after.request.homingAuxiliary == before.request.homingAuxiliary && sentCount() == writes);
        assert(!std::memcmp(&before,&after,sizeof(before)));
        ownerReply(settingId,words({static_cast<uint16_t>(auxiliary ? 7 : 30)}));
        advanceActions(*app,hardware.time);
        const auto write = crc({1,6,0,static_cast<uint8_t>(auxiliary ? 0x30 : 0x20),0,static_cast<uint8_t>(auxiliary ? 7 : 30)});
        ownerReply(settingId,write); assert(hardware.tx == write);
        advanceActions(*app,hardware.time);
        assert(app->axis.generation == generation + 1 && !app->configuration.operationId);
        ownerReply(settingId,words({static_cast<uint16_t>(auxiliary ? 7 : 30)}));
        advanceActions(*app,hardware.time);
        assert(copySettingsResult(settingId,after) && after.state == ReadState::SUCCEEDED &&
            after.deadlineUs == before.deadlineUs && after.configurationGeneration == generation);
        advanceReads(*app,hardware.time); pump(64);
        ESS::ReadContext old; assert(copyReadResult(historical,old) && old.state == ReadState::SUCCEEDED &&
            old.configurationGeneration == generation && old.deadlineUs == readDeadline);
        assert(old.observations[0].length == response.size() &&
            !std::memcmp(old.observations[0].raw,response.data(),response.size()));
        assert(app->homingParameters.operationId == oldParameters && !app->velocityParameters.operationId &&
            !app->homePrerequisites.auxiliaryQualified && !app->configuration.operationId);
        assert(sentCount() == writes + 3 && !submitHome(request(),unchanged) && unchanged == 77);
        if (emit) { emitRetainedResult(historical); emitRetainedResult(settingId); }
        assert(releaseOperation(settingId) && releaseOperation(historical));
        checkedBaseline(); // New reads can restore observations, never caller qualification.
        const auto refreshedWrites = sentCount();
        assert(!submitHome(request(),unchanged) && !installHomeQualification(qualification) && unchanged == 77);
        assert(!app->homePrerequisites.methodQualified && sentCount() == refreshedWrites);
        assert(installHomeQualification(supplied()));
        const auto home = admit(); assert(cancel(app,home) == Probe::Action::OK); pump(64);
        assert(!view(home).pending && !copiedHome(home).stagingEvidence.txAccepted && sentCount() == refreshedWrites);
    }
}
void lostSettingAckAcrossRecoveryAndNewAdmission(bool emit = false) {
    fresh(); qualify(); uint32_t settingId = 0;
    assert(submitHomingAuxiliary(ESS::HomingAuxiliary::KEEP_POSITION_SET_ZERO,settingId));
    ownerReply(settingId,words({7})); advanceActions(*app,hardware.time);
    waitTx(settingId); assert(hardware.tx == crc({1,6,0,0x30,0,7}));
    // Deliberately lose this one write ACK; no retry is scheduled.
    for (unsigned i = 0; i < 5000 && view(settingId).pending; ++i) {
        advanceHardware(hardware.time + 1000); serviceApplication();
    }
    ESS::DriverContext lost, retained;
    assert(!view(settingId).pending && copySettingsResult(settingId,lost) && lost.uncertain &&
        lost.effects == 1 && lost.progress[0].execution == ActionExecution::UNKNOWN && !lost.progress[0].acknowledged);
    const auto writes = sentCount(); reset(app); pump(64);
    assert(copySettingsResult(settingId,retained) && !std::memcmp(&lost,&retained,sizeof(lost)) && sentCount() == writes);
    uint32_t recovery = 0; assert(recover(app,0,recovery) == Probe::Action::OK);
    for (unsigned i = 0; i < 25000 && view(recovery).pending; ++i) step();
    assert(!view(recovery).pending && view(recovery).recoveryResult.outcome == Rtu::RecoveryOutcome::RECOVERED);
    assert(copySettingsResult(settingId,retained) && !std::memcmp(&lost,&retained,sizeof(lost)) && sentCount() == writes);
    checkedBaseline(); uint32_t unchanged = 77; const auto refreshedWrites = sentCount();
    assert(!submitHome(request(),unchanged) && unchanged == 77 && sentCount() == refreshedWrites);
    assert(copySettingsResult(settingId,retained) && !std::memcmp(&lost,&retained,sizeof(lost)));
    assert(installHomeQualification(supplied())); const auto home = admit();
    assert(cancel(app,home) == Probe::Action::OK); pump(64);
    assert(!view(home).pending && !copiedHome(home).stagingEvidence.txAccepted && sentCount() == refreshedWrites);
    assert(copySettingsResult(settingId,retained) && !std::memcmp(&lost,&retained,sizeof(lost)));
    if (emit) emitRetainedResult(settingId);
    assert(releaseOperation(home) && releaseOperation(settingId));
}
void oldReadAfterRebind(bool emit = false) {
    fresh(); qualify(); uint32_t historical = 0; assert(submitHomingParameterRead(historical));
    ownerReply(historical,words({7,35,60,30,100,0,0}));
    const auto binding = app->bindingGeneration, writes = sentCount();
    assert(selectTarget(app,2) == Probe::Action::BUSY && app->bindingGeneration == binding && sentCount() == writes);
    advanceReads(*app,hardware.time); pump(64);
    ESS::ReadContext old, retained; assert(copyReadResult(historical,old) && old.state == ReadState::SUCCEEDED);
    assert(selectTarget(app,2) == Probe::Action::OK && app->bindingGeneration == binding + 1);
    assert(!app->homePrerequisites.target.id && sentCount() == writes);
    uint32_t current = 0; assert(submitHomingParameterRead(current));
    readReply(current,words({7,35,60,30,100,0,0})); // Old address1 reply to an address2 request.
    pump(64); assert(hardware.tx[0] == 2 && !view(current).pending);
    ESS::ReadContext failed; assert(copyReadResult(current,failed) && failed.state == ReadState::FAILED &&
        failed.target.address == 2 && failed.target.generation == binding + 1 && failed.outcome == ReadOutcome::REPLY_ERROR);
    assert(copyReadResult(historical,retained) && !std::memcmp(&old,&retained,sizeof(old)));
    assert(app->homingParameters.target.generation != app->bindingGeneration && !app->homePrerequisites.target.id);
    const auto after = sentCount(); pump(); assert(sentCount() == after);
    if (emit) { emitRetainedResult(historical); emitRetainedResult(current); }
    assert(releaseOperation(historical) && releaseOperation(current));
}
void parameterReadConsoleFailureAndCapacity() {
    fresh();
    for (const char* invalid : {"@1 home read extra","@2 home read 1 extra","@3 home read 0","@4 home read 248",
        "@5 home read -1","@6 home read 2","@7 home reads"}) {
        command(std::string(invalid)+"\n");
        assert(Serial.output.find("\"ok\":false") != std::string::npos && !sentCount());
    }
    command("home read 2\n"); // Real admission refusal must name the callable family in human help.
    assert(Serial.output.find("Hint: help home shows syntax") != std::string::npos && !sentCount());
    command("@8 home read\n"); const auto id = app->latestOperationId;
    assert(Serial.output.find("\"command\":\"home-read\"") != std::string::npos);
    command("@9 result "+std::to_string(id)+"\n"); assert(Serial.output.find("\"read_kind\":\"homing_parameters\"") != std::string::npos);
    parameterReply(id);
    assert(Serial.output.find("\"raw_offset_words\":[4660,43981]") != std::string::npos);
    assert(releaseOperation(id)); command("@10 result "+std::to_string(id)+"\n");
    assert(Serial.output.find("\"ok\":false") != std::string::npos);
    const auto failed = parameterRead(); parameterReply(failed,{1,0x83,2,0xC0,0xF1});
    ESS::ReadContext copy;
    assert(copyReadResult(failed,copy) && copy.outcome == ReadOutcome::REPLY_ERROR && copy.observations[0].length == 5);
    assert(app->homingParameters.operationId == id && app->homingParameters.rawOffsetWords[1] == 0xABCD);
    assert(releaseOperation(failed));
    fresh(); const auto cancelled = parameterRead(); assert(cancel(app,cancelled) == Probe::Action::OK); pump();
    assert(copyReadResult(cancelled,copy) && copy.outcome == ReadOutcome::CANCELLED && !sentCount());
    assert(releaseOperation(cancelled));
    fresh(); uint32_t retained[REQUEST_CAPACITY] = {};
    for (auto& kept : retained) { kept = parameterRead(); parameterReply(kept); }
    uint32_t unchanged = 77; assert(!submitHomingParameterRead(unchanged) && unchanged == 77 && sentCount() == REQUEST_CAPACITY);
    for (auto kept : retained) assert(copyReadResult(kept,copy) && copy.state == ReadState::SUCCEEDED);
    for (auto kept : retained) assert(releaseOperation(kept));
}
void parameterReadHumanTerminal() {
    const std::vector<uint8_t> unknownReply = {1,3,14,0xFF,0xFF,0xFF,0xFC,0xF1,0x23,0xE2,0x34,0xD3,0x45,0xC4,0x56,0xB5,0x67,0x38,1};
    for (const bool unknown : {false, true}) {
        fresh();
        const auto desired = app->simple.desired;
        const auto generation = app->axis.generation;
        command("home read\n");
        const auto id = app->latestOperationId;
        assert(id && view(id).pending && view(id).typedRead && !findRecord(*app,id)->programmaticRead);
        parameterReply(id, unknown ? unknownReply : HOME_ZERO);
        pump(); // Inspect the delivered human result before another command can recycle it.
        assert(Serial.output.find("[OK] home-read") != std::string::npos);
        for (const char* text : {unknown ? "Raw auxiliary: 65535" : "Raw auxiliary: 7",
            unknown ? "Raw method: 65532" : "Raw method: 35",
            unknown ? "Raw search speed: 61731" : "Raw search speed: 60",
            unknown ? "Raw return speed: 57908" : "Raw return speed: 30",
            unknown ? "Raw ramp time: 54085" : "Raw ramp time: 100",
            unknown ? "Raw offset words: 50262, 46439" : "Raw offset words: 0, 0",
            unknown ? "Auxiliary known: no" : "Auxiliary known: yes",
            unknown ? "Method known: no" : "Method known: yes",
            unknown ? "Method support: unknown" : "Method support: implemented",
            unknown ? "Search speed word within numeric policy: no" : "Search speed word within numeric policy: yes",
            unknown ? "Return speed word within numeric policy: no" : "Return speed word within numeric policy: yes",
            unknown ? "Ramp word within numeric policy: no" : "Ramp word within numeric policy: yes"})
            assert(Serial.output.find(text) != std::string::npos);
        for (const char* text : {"Speed scale resolution: unresolved scale", "Ramp scale resolution: unresolved scale",
            "Offset word order resolution: unresolved word-order applicability",
            "Offset signed resolution: unresolved signed encoding", "Offset scale resolution: unresolved scale",
            "Raw zero offset does not establish a calibrated origin.",
            "Range flags use library numeric policy bounds; drive limits remain unqualified."})
            assert(Serial.output.find(text) != std::string::npos);
        ESS::ReadContext retained;
        assert(copyReadResult(id,retained) && retained.state == ReadState::SUCCEEDED);
        assert(sentCount() == 1 && hardware.tx[1] == 3 && !app->owner.pending() && !axisReserved(*app,1));
        const auto& p = app->homePrerequisites;
        assert(!p.methodQualified && !p.nativeRatesQualified && !p.nativeRampQualified && !p.zeroOffsetQualified &&
            !p.auxiliaryQualified && !p.inputsQualified && !p.indexQualified && !p.readinessQualified &&
            !p.referenceSemanticsQualified && p.observedUs == 0);
        assert(app->axis.generation == generation && !app->axis.originKnown && !app->coordinateReference.nativeKnown);
        const auto& current = app->simple.desired;
        assert(current.speedRpm == desired.speedRpm && current.acceleration == desired.acceleration &&
            current.deceleration == desired.deceleration && current.accelerationKnown == desired.accelerationKnown &&
            current.decelerationKnown == desired.decelerationKnown && current.setup == desired.setup &&
            current.scaleKnown == desired.scaleKnown && current.stepsPerTurn.numerator == desired.stepsPerTurn.numerator &&
            current.stepsPerTurn.denominator == desired.stepsPerTurn.denominator);
        assert(releaseOperation(id));
    }
}
// Wired bench 06 Implement 4: `home restore` writes the exact six words
// 0x0031..0x0036 of an earlier checked home read of the same drive and binding
// (a raw nonzero offset included, D7) with no start, then reads them back.
uint32_t homeSnapshot(std::initializer_list<uint16_t> seven) {
    uint32_t id = 0; assert(submitHomingParameterRead(id));
    readReply(id, words(seven)); pump(64);
    assert(app->homingParameters.operationId == id && releaseOperation(id)); return id;
}
Probe::ParameterWriteView restoreView(uint32_t id) { Probe::ParameterWriteView v; assert(copyParameterWrite(id, v)); return v; }
// Answer the session's current frame, then service until its phase changes or it ends.
void serveRestore(uint32_t id, const std::vector<uint8_t>& response) {
    const uint8_t phase = app->parameterWrite.phase;
    for (unsigned i = 0; i < 25000 && !app->owner.txAccepted(app->parameterWrite.request); ++i) step();
    assert(app->owner.txAccepted(app->parameterWrite.request));
    scheduleReply(std::max(hardware.writeStarted + hardware.tx.size()*87 + 1000, hardware.time + 1000), response);
    for (unsigned i = 0; i < 25000 && restoreView(id).pending && app->parameterWrite.phase == phase; ++i) step();
}
void restoreState(uint16_t motion = 1, uint16_t speed = 0) {
    command("@91 read state\n"); const uint32_t state = app->latestOperationId;
    readReply(state, words({0, motion, 0, 0, 0, 0, speed})); pump(64);
    assert(releaseOperation(state));
}
const std::vector<uint8_t> HOME_RESTORE_WRITE = crc({1,16,0,0x31,0,6,12,0,24,0,120,0,60,0,100,0,1,0,2});
void softLimitRestoreSource() {
    // S4: the auxiliary check also records the entire home window.
    fresh();
    const auto first = homeSnapshot({0,24,120,60,100,0,0});
    const auto second = homeSnapshot({0,24,120,60,100,0,0});
    homeSnapshot({0,24,120,60,100,0,0});
    homeSnapshot({7,24,120,60,100,0,0});
    homeSnapshot({7,24,120,60,100,0,0});
    for (unsigned i = 0; i < 3; ++i) homeSnapshot({7,35,60,30,100,0,0});
    homeSnapshot({0,35,60,30,100,0,0});
    checkedBaseline();
    baselineWrites = hardware.writes;
    uint32_t id = 77;
    assert(!restoreHomingParameters(second, id) && id == 77 && sentCount() == 0);
    assert(restoreHomingParameters(first, id));
    serveRestore(id, crc({1,16,0,0x31,0,6}));
    serveRestore(id, words({24,120,60,100,0,0}));
    const auto v = restoreView(id);
    assert(v.ok && v.snapshotId == first && sentCount() == 2);
    assert(v.words[0] == 24 && v.words[1] == 120 && v.words[2] == 60);
}
void homeRestoreRoutes() {
    fresh(); checkedBaseline();
    const auto snapshot = homeSnapshot({7,24,120,60,100,1,2});
    const auto later = homeSnapshot({7,35,60,30,100,0,0}); // As home staging leaves them.
    assert(later != snapshot);
    baselineWrites = hardware.writes;
    uint32_t id = 77;
    // Stale or foreign sources refuse before TX and keep the output.
    assert(!restoreHomingParameters(0, id) && id == 77);
    assert(!restoreHomingParameters(later + 100, id) && id == 77);
    assert(!restoreVelocityParameters(snapshot, id) && id == 77); // Wrong kind of source.
    assert(sentCount() == 0);
    assert(restoreHomingParameters(snapshot, id) && id != 77);
    assert(axisReserved(*app, 1) && restoreView(id).pending && restoreView(id).kind == Probe::ParameterWriteKind::HOME_RESTORE);
    uint32_t second = 0; assert(!restoreHomingParameters(snapshot, second) && !second); // One session.
    serveRestore(id, crc({1,16,0,0x31,0,6}));
    assert(sentCount() == 1 && app->parameterWrite.phase == 2);
    assert(!app->homingParameters.operationId && !app->homePrerequisites.target.id); // Expired by the possible write.
    serveRestore(id, words({24,120,60,100,1,2}));
    assert(hardware.tx == crc({1,3,0,0x31,0,6}));
    auto v = restoreView(id);
    assert(!v.pending && v.ok && v.readbackKnown && !v.unsettled && v.execution == ActionExecution::ACKNOWLEDGED);
    assert(v.snapshotId == snapshot && v.first == 0x31 && v.count == 6 && v.words[4] == 1 && v.words[5] == 2);
    assert(!std::strcmp(v.error, "none") && sentCount() == 2 && !axisReserved(*app, 1));
    // Readback mismatch: reported, never repaired by another write.
    checkedBaseline(); const auto again = homeSnapshot({7,24,120,60,100,1,2});
    baselineWrites = hardware.writes;
    assert(restoreHomingParameters(again, id));
    serveRestore(id, crc({1,16,0,0x31,0,6})); serveRestore(id, words({24,120,60,100,1,3}));
    v = restoreView(id);
    assert(!v.ok && !std::strcmp(v.error, "readback_mismatch") && !v.unsettled && sentCount() == 2);
    pump(2000); assert(sentCount() == 2);
    // A lost acknowledgement: uncertain, no replay, the next write refused until a home read.
    checkedBaseline(); const auto lost = homeSnapshot({7,24,120,60,100,1,2});
    baselineWrites = hardware.writes;
    assert(restoreHomingParameters(lost, id));
    for (unsigned i = 0; i < 25000 && !app->owner.txAccepted(app->parameterWrite.request); ++i) step();
    for (unsigned i = 0; i < 200000 && restoreView(id).pending; ++i) step();
    v = restoreView(id);
    assert(!v.pending && !v.ok && v.unsettled && v.execution == ActionExecution::UNKNOWN && !std::strcmp(v.error, "write_unknown"));
    assert(sentCount() == 1 && hardware.tx == HOME_RESTORE_WRITE && !axisReserved(*app, 1));
    uint32_t refused = 0; assert(!restoreHomingParameters(lost, refused) && !refused);
    pump(5000); assert(sentCount() == 1); // Nothing is resent.
    uint32_t recovery = 0; assert(recover(app, 0, recovery) == Probe::Action::OK);
    for (unsigned i = 0; i < 25000 && view(recovery).pending; ++i) step();
    assert(view(recovery).recoveryResult.outcome == Rtu::RecoveryOutcome::RECOVERED);
    assert(app->parameterWrite.view.unsettled); // Recovery is not a readback.
    assert(!restoreHomingParameters(lost, refused) && !refused);
    checkedBaseline(); // Refreshed config and state; the home read inside settles it.
    assert(!app->parameterWrite.view.unsettled && !axisReserved(*app, 1));
    const auto settled = app->homingParameters.operationId;
    baselineWrites = hardware.writes;
    assert(restoreHomingParameters(settled, id)); // Admitted again only after the checked read.
    serveRestore(id, crc({1,16,0,0x31,0,6})); serveRestore(id, words({35,60,30,100,0,0}));
    assert(restoreView(id).ok);
    // Moving or fast feedback, another drive, a rebinding: refused before TX.
    checkedBaseline(); const auto moving = homeSnapshot({7,24,120,60,100,1,2});
    restoreState(1 | 4); baselineWrites = hardware.writes; id = 77;
    assert(!restoreHomingParameters(moving, id) && id == 77);
    restoreState(1, 5); assert(!restoreHomingParameters(moving, id) && id == 77);
    restoreState(1, 0); baselineWrites = hardware.writes;
    assert(restoreHomingParameters(moving, id)); // Stopped again: admitted.
    serveRestore(id, crc({1,16,0,0x31,0,6})); serveRestore(id, words({24,120,60,100,1,2}));
    assert(restoreView(id).ok && sentCount() == 2);
    checkedBaseline(); const auto other = homeSnapshot({7,24,120,60,100,1,2});
    command("@95 useaddr 2\n"); baselineWrites = hardware.writes; id = 77;
    assert(!restoreHomingParameters(other, id) && id == 77 && sentCount() == 0);
    command("@96 useaddr 1\n");
    assert(!restoreHomingParameters(other, id) && id == 77 && sentCount() == 0); // Older binding of drive 1.
    // Wired bench 06 O7: the first checked read of the binding stays available
    // after many later reads (six evicted it from the old four-entry ring).
    fresh(); checkedBaseline(); // Its home read is the first of this binding.
    const auto first = app->homingParameters.operationId;
    for (unsigned i = 0; i < 12; ++i) homeSnapshot({7,35,60,30,100,0,0});
    baselineWrites = hardware.writes;
    assert(restoreHomingParameters(first, id) && restoreView(id).words[0] == 35);
    serveRestore(id, crc({1,16,0,0x31,0,6})); serveRestore(id, words({35,60,30,100,0,0}));
    assert(restoreView(id).ok && sentCount() == 2);
    checkedBaseline(); // A later read is a rotating entry; the pinned first read is unchanged.
    uint32_t pinned = 0; assert(restoreHomingParameters(first, pinned));
    serveRestore(pinned, crc({1,16,0,0x31,0,6})); serveRestore(pinned, words({35,60,30,100,0,0}));
    command("@97 useaddr 2\n"); command("@98 useaddr 1\n"); checkedBaseline();
    id = 77; assert(!restoreHomingParameters(first, id) && id == 77); // A new binding pins its own first read.
    assert(app->homeSnapshots[0].operationId == app->homingParameters.operationId);
    // An input with function 11 (home enable) refuses without a CONFIGURE record.
    fresh(); checkedBaseline(35, false, 0, 11);
    const auto homeInput = homeSnapshot({7,24,120,60,100,0,0});
    baselineWrites = hardware.writes; id = 77;
    const auto status = restoreHomingParameters(homeInput, id);
    assert(!status && status.detail == static_cast<int32_t>(Probe::Action::QUALIFICATION_REQUIRED) && id == 77 && sentCount() == 0);
}
// Wired bench 10 and 13: no image has a pair experiment admission. Every
// `driver experiment` form and a nonzero home offset without the offset facts
// refuse before TX; stated offset facts with auxiliary 7 stay zero-only.
void productionRefusesPairExperiments() {
    fresh(); qualify(); baselineWrites = hardware.writes;
    for (const char* line : {"@140 driver experiment pair 55 1 2\n", "@141 driver experiment pair 96 1 4097\n",
                             "@142 driver experiment pair 55 0 300\n", "@143 driver experiment pair 55 restore 9\n",
                             "@147 driver experiment inspect\n"}) {
        Serial.input = line; Serial.output.clear(); pump();
        assert(Serial.output.find("\"command\":\"driver-experiment\",\"ok\":false,\"result\":\"unsupported\"") != std::string::npos);
    }
    Probe::ParameterWriteRequest r; r.kind = Probe::ParameterWriteKind::NONE;
    uint32_t id = 77; assert(startParameterWrite(*app, r, id) == Probe::Action::INVALID && id == 77);
    Serial.input = "@144 home 35 60 30 100 500\n"; Serial.output.clear(); pump();
    assert(Serial.output.find("\"result\":\"unresolved\"") != std::string::npos);
    Serial.input = "@145 home 35 60 30 100 -500 1\n"; Serial.output.clear(); pump();
    assert(Serial.output.find("\"result\":\"unresolved\"") != std::string::npos);
    Serial.input = "@146 home 35 60 30 100 0\n"; Serial.output.clear(); pump();
    assert(Serial.output.find("invalid_arguments") != std::string::npos); // Zero is stated as `zero`.
    assert(!sentCount() && !axisReserved(*app, 1));
}
// Actual replies from the restore route, for the host parser's parity check.
void emitRestoreReplies() {
    const auto emit = [](const std::string& line) {
        command(line + "\n"); pump(64); std::fwrite(Serial.output.data(),1,Serial.output.size(),stdout);
    };
    fresh(); checkedBaseline();
    emit("@860 home restore inspect");
    emit("@861 home restore 999");
    const auto snapshot = homeSnapshot({7,24,120,60,100,1,2});
    emit("@862 home restore " + std::to_string(snapshot));
    const auto id = app->parameterWrite.view.operationId;
    serveRestore(id, crc({1,16,0,0x31,0,6})); serveRestore(id, words({24,120,60,100,1,2}));
    emit("@863 home restore inspect");
    checkedBaseline(); const auto mismatch = homeSnapshot({7,24,120,60,100,1,2});
    emit("@864 home restore " + std::to_string(mismatch));
    const auto bad = app->parameterWrite.view.operationId;
    serveRestore(bad, crc({1,16,0,0x31,0,6})); serveRestore(bad, words({24,120,60,100,1,3}));
    emit("@865 home restore inspect");
    checkedBaseline(); const auto lost = homeSnapshot({7,24,120,60,100,1,2});
    emit("@866 home restore " + std::to_string(lost));
    for (unsigned i = 0; i < 200000 && app->parameterWrite.view.pending; ++i) step();
    emit("@867 home restore inspect");
    emit("@868 home restore " + std::to_string(lost));
}
// Actual replies from every qualification route, for the host parser's parity check.
void emitQualificationReplies() {
    const auto emit = [](const std::string& line) {
        command(line + "\n"); pump(64); std::fwrite(Serial.output.data(),1,Serial.output.size(),stdout);
    };
    fresh(); writeResponseConfirmed = true;
    const std::string facts = "mechanics rates ramp zero-offset auxiliary inputs";
    emit("@800 home 35 60 30 100 zero");
    emit("@801 velocity 30 rpm native 200 configured normal");
    emit("@802 position-clear");
    emit("@803 home qualification install 35 60 30 100 " + facts);
    emit("@804 velocity qualification install rpm ramp inputs");
    emit("@805 motion-profile start-speed relation 30 20");
    checkedBaseline();
    emit("@806 home qualification install 35 60 30 100 mechanics");
    emit("@807 home qualification install 35 60 30 100 " + facts + " bogus");
    emit("@808 home qualification install 35 60 30 100 " + facts + " rates");
    emit("@809 home qualification install 35 60 30 100 " + facts + " index");
    uint32_t offset = 0; assert(submitHomingParameterRead(offset));
    readReply(offset,words({7,35,60,30,100,0,5})); pump(64); assert(releaseOperation(offset));
    emit("@810 home qualification install 35 60 30 100 " + facts);
    assert(submitHomingParameterRead(offset));
    readReply(offset,words({7,35,60,30,100,0,0})); pump(64); assert(releaseOperation(offset));
    emit("@811 home qualification install 35 60 30 100 " + facts);
    emit("@812 home qualification revoke");
    emit("@813 velocity qualification revoke");
    emit("@814 position-clear qualification install clear-semantics");
    emit("@815 position-clear qualification revoke");
}
void emitConsoleResults() {
    for (const int method : {1,2,3,4,5,6,7,8,9,10,11,12,13,14,17,18,19,20,21,22,23,24,25,26,27,28,29,30,33,34,35}) {
        fresh(); qualify(false,method); const auto id = admit(method); reply(id); reply(id);
        if (method != 35) reply(id,observed(4));
        reply(id,observed(3)); reply(id,words(0,0));
        assert(copiedHome(id).completion == ActionCompletion::OBSERVED);
        command("@900 result " + std::to_string(id) + "\n"); pump(64);
        assert(Serial.output.find("\"qualification_revoked\":false") != std::string::npos);
        std::fwrite(Serial.output.data(),1,Serial.output.size(),stdout);
    }
    // H7 interrupts a running search before completion.
    fresh(); qualify(false,24); const auto search = admit(24);
    reply(search); reply(search); reply(search,observed(4));
    ActionRequest stop; stop.kind = ActionKind::STOP;
    stop.stop.behavior = StopBehavior::CONFIGURED_DECELERATION;
    uint32_t stopping = 0;
    assert(startAction(app,82,1,stop,stopping) == Probe::Action::OK);
    reply(stopping); reply(stopping,words(0,1));
    assert(view(search).interruptedByStop && copiedHome(search).qualificationRevoked);
    assert(!app->coordinateReference.nativeKnown && !axisReserved(*app,1));
    emitRetainedResult(search);
    fresh(); qualify(); const auto id = admit(); reply(id); reply(id); reply(id,observed(3)); waitTx(id);
    assert(revokeHomeQualification()); reply(id,words(0,0));
    assert(copiedHome(id).zeroEvidence.length == 9 && copiedHome(id).outcome == ActionOutcome::CANCELLED);
    command("@901 result " + std::to_string(id) + "\n"); pump(64);
    assert(Serial.output.find("\"qualification_revoked\":true") != std::string::npos);
    std::fwrite(Serial.output.data(),1,Serial.output.size(),stdout);
    fresh(); qualify(); const auto unknown = admit(); reply(unknown); reply(unknown); reply(unknown,observed(0x8003));
    assert(copiedHome(unknown).outcome == ActionOutcome::REPLY_ERROR &&
        copiedHome(unknown).status.detail == static_cast<int32_t>(ESS::HomeError::READINESS));
    command("@902 result " + std::to_string(unknown) + "\n"); pump(64);
    std::fwrite(Serial.output.data(),1,Serial.output.size(),stdout);
}
}
int main(int argc, char** argv) {
    if (argc == 2 && !std::strcmp(argv[1],"--emit-uncertain-home-results")) { unconfirmedHomeObservation(true); return 0; }
    if (argc == 2 && !std::strcmp(argv[1],"--emit-console-results")) { emitConsoleResults(); return 0; }
    if (argc == 2 && !std::strcmp(argv[1],"--emit-qualification-replies")) { emitQualificationReplies(); return 0; }
    if (argc == 2 && !std::strcmp(argv[1],"--emit-restore-replies")) { emitRestoreReplies(); return 0; }
    if (argc == 2 && !std::strcmp(argv[1],"--emit-integration-results")) {
        settingsAndDelayedParameterReads(true); lostSettingAckAcrossRecoveryAndNewAdmission(true); oldReadAfterRebind(true); return 0;
    }
    limitBranchesThroughPublicAndConsoleRoutes(); originBranchesThroughPublicAndConsoleRoutes();
    limitAssistedBranchesThroughRoutes(POSITIVE_BRANCHES,3,2);
    limitAssistedBranchesThroughRoutes(NEGATIVE_BRANCHES,5,3); limitAssistedAdmissionUsesBothInputs();
    switchAdmissionUsesCheckedFacts(); switchFailuresAndInterruption(); switchObservationBounds();
    limitHomeToleratesOriginAndReportsStopInput();
    qualificationLifecycleAndBindings(); qualificationMappingAndLogicalInputs(); revocationAndCancellationConserveEvidence();
    qualificationConsoleInspection();
    homeStagingCancelsEarlierGenerationStateRead();
    queuedReadContradictionPreventsTrigger(); movingMethodsAndInsufficientObservations(); stopPulseBetweenHomePolls();
    unknownMotionCannotEstablishReference();
    parameterReadApplicationPath(); parameterReadQualificationAndHistory(); parameterReadConsoleFailureAndCapacity(); parameterReadHumanTerminal();
    settingsAndDelayedParameterReads();
    lostSettingAckAcrossRecoveryAndNewAdmission(); oldReadAfterRebind();
    productionAndFixtureGates(); completeAndInvalidateReference(); oldFlagsAndPartialSetup(); unconfirmedHomeObservation();
    stopAtBoundariesAndUnsentExpiry(); orderedSharedMotionCachePreservesNewHomeReference();
    feedbackAfterHomeUsesTheNewZeroWitness();
    softLimitRestoreSource();
    homeRestoreRoutes();
    productionRefusesPairExperiments();
}
