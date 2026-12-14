// SPDX-License-Identifier: MIT
#include "ProbeConsole.h"
#include "ConsoleReport.h"
#include "ConsoleText.h"
#include "../common/Lc57RtuValidator.h"
#include "../common/Tl57RtuValidator.h"
#include <MotorControlRS/profiles/ess_rs/Codec.h>
#include <MotorControlRS/profiles/ess_rs/Traffic.h>
#include <MotorControlRS/profiles/ess_rs/Registers.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Registers.h>
#include <cstring>
#include <initializer_list>

namespace MotorControlRSExample { namespace Probe {
namespace {
namespace Core = MotorControlRS;
namespace Ess = Core::ESS_RS;
namespace TL = Core::Lichuan_TL57_RS485;
namespace LC = Core::Lichuan_LC57BK_RS485;
using ConsoleReport::append;
using ConsoleReport::appendHex;
using ConsoleReport::boolean;

struct LichuanTraffic {
    uint8_t address = 0, function = 0, exceptionCode = 0;
    uint16_t start = 0, count = 0, words[TL::MAX_READ_REGISTERS] = {};
    std::size_t wordCount = 0;
    bool isException = false;
};
uint16_t wireWord(const uint8_t* bytes) {
    return static_cast<uint16_t>((uint16_t(bytes[0]) << 8) | bytes[1]);
}

// This observer has copied wire bytes only. For FC06 the three reviewed
// LC57BK register/value policies are disjoint. Testing them here cannot admit work.
Core::Status decodeLichuan(const Core::TrafficRecord& record, const Core::TrafficRecord* request, LichuanTraffic& out) {
    const bool tl = record.profile == Core::DriveProfile::LICHUAN_TL57;
    const bool rx = record.kind == Core::TrafficKind::RX;
    const auto* tx = rx ? request : &record;
    const auto limit = tl ? TL::MAX_REQUEST_LEN : LC::MAX_REQUEST_LEN;
    if (!tx || !tx->complete || tx->length < 8 || tx->length > limit || !record.complete)
        return Core::Status(Core::Err::FRAME_ERROR, tl ? static_cast<int>(TL::FrameError::LENGTH) : static_cast<int>(LC::FrameError::ARGUMENT), "complete Lichuan request required");
    Rtu::Expectation expected;
    expected.profile = record.profile;
    expected.address = tx->bytes[0]; expected.function = tx->bytes[1];
    expected.first = wireWord(tx->bytes + 2);
    expected.count = expected.function == 6 ? 1 : wireWord(tx->bytes + 4);
    expected.value = expected.function == 6 ? wireWord(tx->bytes + 4) : 0;
    Rtu::Request copy;
    copy.bytes = tx->bytes; copy.length = tx->length;
    copy.replyLength = expected.function == 3 ? 5U + 2U * expected.count : 8U;
    auto validator = tl ? Rtu::tl57Validator() : Rtu::lc57Validator();
    if (expected.function == 6 && !validator.checkRequest(expected, copy)) {
        if (tl) {
            for (auto kind : {TL::SingleWrite::ACTION, TL::SingleWrite::OUTPUT, TL::SingleWrite::COMMISSIONING}) {
                validator = Rtu::tl57Validator(kind);
                if (validator.checkRequest(expected, copy)) break;
            }
        } else {
            validator = Rtu::lc57Validator(LC::SingleWrite::ACTION);
            if (!validator.checkRequest(expected, copy)) validator = Rtu::lc57Validator(LC::SingleWrite::COMMISSIONING);
        }
    }
    if (!validator.checkRequest(expected, copy))
        return tl ? Core::Status(Core::Err::INVALID_CONFIG, 0, "invalid copied TL57 request") :
            Core::Status(Core::Err::FRAME_ERROR, static_cast<int>(LC::FrameError::ARGUMENT), "invalid copied LC57BK request");
    out.address = expected.address; out.function = expected.function;
    out.start = expected.first; out.count = expected.count;
    if (rx) {
        bool rejection = false;
        const auto status = validator.checkReplyWithRequest(expected, tx->bytes, tx->length, record.bytes, record.length, rejection);
        if (!status) {
            if (status.code == Core::Err::EXCEPTION) {
                out.isException = true; out.exceptionCode = static_cast<uint8_t>(status.detail);
            }
            return status;
        }
    }
    const uint8_t* words = nullptr;
    if (rx && expected.function == 3) words = record.bytes + 3;
    else if (expected.function == 6) words = tx->bytes + 4;
    else if (!rx && expected.function == 16) words = tx->bytes + 7;
    if (words) {
        out.wordCount = expected.count;
        for (std::size_t i = 0; i < out.wordCount; ++i) out.words[i] = wireWord(words + 2 * i);
    }
    return Core::Ok();
}

template<class Decoded, class Lookup>
bool appendDecoded(char* output, std::size_t capacity, std::size_t& used, const Decoded& decoded,
                   Core::Status status, unsigned error, Lookup lookup) {
    if (!append(output,capacity,used,"\"%s\",\"decode_detail\":%ld,\"frame_error\":%u,\"decoded\":",Core::errToString(status.code),static_cast<long>(status.detail),static_cast<unsigned>(error))) return false;
    if (status || (status.code==Core::Err::EXCEPTION && decoded.isException)) {
        if (!append(output,capacity,used,"{\"address\":%u,\"function\":%u,\"register_start\":%u,\"register_count\":%u,\"exception\":%s,\"exception_code\":%u,\"words\":[",decoded.address,decoded.function,decoded.start,decoded.count,boolean(decoded.isException),decoded.exceptionCode)) return false;
        for (std::size_t i=0;i<decoded.wordCount;++i)
            if (!append(output,capacity,used,"%s%u",i?",":"",decoded.words[i])) return false;
        if (!append(output,capacity,used,"],\"function_name\":\"%s\",\"register_names\":[",decoded.function==3?"read_registers":decoded.function==6?"write_register":"write_registers")) return false;
        for (std::size_t i=0;i<decoded.count;++i) {
            const char* name=lookup(static_cast<uint16_t>(decoded.start+i));
            if (name) {
                if (!append(output,capacity,used,"%s\"%s\"",i?",":"",name)) return false;
            } else if (!append(output,capacity,used,"%snull",i?",":"")) return false;
        }
        if (!append(output,capacity,used,"]}")) return false;
    } else if (!append(output,capacity,used,"null")) return false;
    return true;
}

// A documented FC03 exception example (`read exception 3|5|6`) is outside the
// ordinary read policy, so the decoder refuses it and publishes nothing. Name
// the example when the copied request is exactly its frame; the raw bytes and
// the decoder status stay as they are.
const char* exceptionExample(const Core::TrafficRecord* request) {
    if (!request || request->kind != Core::TrafficKind::TX || !request->complete || request->length != 8) return nullptr;
    static constexpr struct { Ess::ExceptionRead read; const char* name; } examples[] = {
        {Ess::ExceptionRead::EMPTY_ADDRESS, "empty_address"}, {Ess::ExceptionRead::READ_COUNT, "read_count"},
        {Ess::ExceptionRead::WRITE_ONLY, "write_only"}};
    for (const auto& example : examples) {
        uint8_t frame[8];
        if (Ess::buildExceptionRead(request->bytes[0], example.read, frame, sizeof(frame)) == sizeof(frame) &&
            !std::memcmp(frame, request->bytes, sizeof(frame))) return example.name;
    }
    return nullptr;
}
} // namespace

bool Console::reportTraffic(const Core::TrafficRecord& record, DebugMode mode,
                          const Core::TrafficRecord* request) noexcept {
    if (mode==DebugMode::OFF || mode>DebugMode::DECODED || outputPending() || !host_.emitLine ||
        record.length>Core::TRAFFIC_MAX_BYTES) return false;
    const bool matching = request && request->kind == Core::TrafficKind::TX && request->complete &&
        request->transaction && request->transaction == record.transaction && request->profile == record.profile &&
        request->sequence && request->sequence < record.sequence && request->length <= Core::TRAFFIC_MAX_BYTES;
    const auto profile = record.kind == Core::TrafficKind::RX && !matching ? Core::DriveProfile::UNKNOWN : record.profile;
    const bool ess = profile == Core::DriveProfile::ESS_RS;
    const bool tl = profile == Core::DriveProfile::LICHUAN_TL57;
    const bool lc = profile == Core::DriveProfile::LICHUAN_LC57BK;
    const bool showExpected = mode==DebugMode::DECODED && record.kind==Core::TrafficKind::RX && matching;
    std::size_t used=0;
    if (!append(output_,sizeof(output_),used,
        "{\"type\":\"traffic\",\"profile\":\"%s\",\"mode\":\"%s\",\"sequence\":%llu,\"transaction\":%llu,\"kind\":\"%s\",\"at_us\":%llu,\"start_us\":%llu,\"end_us\":%llu,\"uncertainty_us\":%lu,\"length\":%u,\"code\":%u,\"complete\":%s,\"raw_hex\":\"",
        ess ? "ess_rs" : lc ? LC57_PROFILE_ID : tl ? TL57_PROFILE_ID : "unknown", mode==DebugMode::RAW?"raw":"decoded",static_cast<unsigned long long>(record.sequence),
        static_cast<unsigned long long>(record.transaction),Core::trafficKindName(record.kind),
        static_cast<unsigned long long>(record.atUs),static_cast<unsigned long long>(record.startUs),
        static_cast<unsigned long long>(record.endUs),static_cast<unsigned long>(record.uncertaintyUs),
        record.length,record.code,boolean(record.complete)) ||
        !appendHex(output_,sizeof(output_),used,record.bytes,record.length) ||
        !append(output_,sizeof(output_),used,"\",\"expected_request_hex\":\"") ||
        !appendHex(output_,sizeof(output_),used,showExpected?request->bytes:nullptr,showExpected?request->length:0) ||
        !append(output_,sizeof(output_),used,"\",\"expected_request_sequence\":%llu,\"decode_status\":",
                static_cast<unsigned long long>(showExpected?request->sequence:0))) return false;
    if (mode == DebugMode::DECODED && (ess || lc || tl) &&
        (record.kind == Core::TrafficKind::TX || record.kind == Core::TrafficKind::RX)) {
        if (ess) {
            Ess::TrafficDecoded decoded;
            Ess::FrameError error = Ess::FrameError::NONE;
            const auto status = Ess::decodeTraffic(record, matching ? request : nullptr, decoded, &error);
            if (!appendDecoded(output_, sizeof(output_), used, decoded, status, static_cast<unsigned>(error), [](uint16_t reg) {
                const auto* entry = Ess::findRegister(reg); return entry ? entry->name : nullptr;
            })) return false;
            const char* example = exceptionExample(record.kind == Core::TrafficKind::TX ? &record : matching ? request : nullptr);
            if (example && !append(output_, sizeof(output_), used, ",\"exception_example\":\"%s\"", example)) return false;
        } else {
            LichuanTraffic decoded;
            const auto status = decodeLichuan(record, matching ? request : nullptr, decoded);
            const unsigned error = tl && status.code == Core::Err::EXCEPTION ? 0u : status.code == Core::Err::EXCEPTION ? static_cast<unsigned>(LC::FrameError::EXCEPTION) :
                static_cast<unsigned>(status.detail);
            if (!appendDecoded(output_, sizeof(output_), used, decoded, status, error, [tl](uint16_t reg) -> const char* {
                if (tl) return reg == 1 ? "RAW_VERSION_WORD" : nullptr;
                const auto* entry = LC::findRegister(reg); return entry ? entry->name : nullptr;
            })) return false;
        }
    } else if (!append(output_,sizeof(output_),used,"null,\"decode_detail\":0,\"frame_error\":0,\"decoded\":null")) return false;
    if (!append(output_,sizeof(output_),used,"}")) return false;
    // Direct, nonblocking, best-effort delivery. No pending-output reservation.
    if (trafficFormat_ == Format::HUMAN) {
        if (!renderHuman(output_,pendingOutput_,sizeof(pendingOutput_))) return false;
        return host_.emitLine(host_.context,pendingOutput_,std::strlen(pendingOutput_));
    }
    return host_.emitLine(host_.context,output_,used);
}

}} // namespace MotorControlRSExample::Probe
