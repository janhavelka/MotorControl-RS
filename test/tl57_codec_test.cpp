// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Codec.h"
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Codec.h"

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <limits>
#include <type_traits>

using MotorControlRS::Err;
using MotorControlRS::Status;
using namespace MotorControlRS::Lichuan_TL57_RS485;

namespace {

enum class Shape { FC03_REQUEST, FC03_REPLY, FC06_REQUEST_OR_ECHO, FC10_REQUEST, FC10_REPLY, EXCEPTION };
enum class Disposition { ADMITTED, EXCLUDED, MALFORMED };
struct PublishedFrame {
    const char* id;
    Shape shape;
    Disposition disposition;
    std::size_t length;
    uint8_t bytes[13];
};
const PublishedFrame PUBLISHED[] = {
#include "tl57_published_vectors.inc"
};
static_assert(sizeof(PUBLISHED) / sizeof(*PUBLISHED) == 53, "complete published corpus");
static_assert(!std::is_convertible<ReadRequest, MultipleWriteRequest>::value, "different request contexts");
static_assert(!std::is_convertible<MotorControlRS::Lichuan_LC57BK_RS485::SingleWrite, SingleWrite>::value,
              "LC57BK write purpose is not a TL57 context");

uint16_t word(const uint8_t* bytes) {
    return static_cast<uint16_t>(bytes[0] * 256u + bytes[1]);
}

bool matches(const PublishedFrame& source, const uint8_t* frame, std::size_t size) {
    return size == source.length && std::memcmp(source.bytes, frame, size) == 0;
}

// Derived test frames use a forward CRC polynomial and reflect input explicitly.
uint16_t reflect(uint16_t value, unsigned bits) {
    uint16_t reversed = 0;
    for (unsigned bit = 0; bit < bits; ++bit) {
        reversed = static_cast<uint16_t>(2u * reversed + (value & 1u));
        value >>= 1;
    }
    return reversed;
}

void seal(uint8_t* frame, std::size_t length) {
    uint16_t crc = 0xFFFF;
    for (std::size_t i = 0; i < length - 2; ++i) {
        crc ^= static_cast<uint16_t>(reflect(frame[i], 8) * 256u);
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = static_cast<uint16_t>(2u * crc ^ ((crc & 0x8000) ? 0x8005u : 0u));
    }
    crc = reflect(crc, 16);
    frame[length - 2] = static_cast<uint8_t>(crc);
    frame[length - 1] = static_cast<uint8_t>(crc >> 8);
}

bool frameError(Status status, FrameError reason) {
    const Err code = reason == FrameError::CRC ? Err::CRC_ERROR : Err::FRAME_ERROR;
    return status.code == code && status.detail == static_cast<int32_t>(reason);
}

bool exercisePublished(const PublishedFrame& source) {
    const uint8_t* bytes = source.bytes;
    const bool admitted = source.disposition == Disposition::ADMITTED;
    if ((calcCrc16(bytes, source.length) == 0) != (source.disposition != Disposition::MALFORMED))
        return false;
    uint8_t frame[MAX_REQUEST_LEN] = {};
    const uint16_t reg = word(bytes + 2);
    const uint16_t value = word(bytes + 4);
    switch (source.shape) {
    case Shape::FC03_REQUEST: {
        const ReadRequest req{bytes[0], reg, value};
        const std::size_t size = buildReadRegisters(req, frame, sizeof(frame));
        if (source.disposition == Disposition::MALFORMED)
            return size == READ_REQUEST_LEN && !matches(source, frame, size);
        return admitted ? matches(source, frame, size) : size == 0;
    }
    case Shape::FC03_REPLY: {
        const ReadRequest req{1, admitted ? uint16_t(0x000A) : uint16_t(0x0004), 1};
        uint16_t output = 0xAAAA;
        std::size_t count = 4;
        const Status status = parseRegisters(bytes, source.length, req, &output, 1, count);
        return admitted ? status.isOk() && count == 1 && output == 0 :
            frameError(status, FrameError::BYTE_COUNT) && count == 0 && output == 0xAAAA;
    }
    case Shape::FC06_REQUEST_OR_ECHO: {
        const SingleWrite kind = reg == 0x004E || reg == 0x004F ? SingleWrite::ACTION : SingleWrite::SETTING;
        const SingleWriteRequest req{bytes[0], reg, value, kind};
        const std::size_t size = buildWriteSingleRegister(req, frame, sizeof(frame));
        const Status status = parseWriteSingleRegister(bytes, source.length, req);
        return admitted ? matches(source, frame, size) && status.isOk() : size == 0 && status.code == Err::UNSUPPORTED;
    }
    case Shape::FC10_REQUEST: {
        const uint16_t words[] = {word(bytes + 7), word(bytes + 9)};
        const std::size_t size = buildWriteMultipleRegisters({bytes[0], reg, value}, words, frame, sizeof(frame));
        return admitted ? matches(source, frame, size) : size == 0;
    }
    case Shape::FC10_REPLY:
        return parseWriteMultipleRegisters(bytes, source.length, {bytes[0], reg, value}).code ==
            (admitted ? Err::OK : Err::UNSUPPORTED);
    case Shape::EXCEPTION:
        return frameError(parseWriteSingleRegister(bytes, source.length, {1, 0x0036, 100, SingleWrite::SETTING}),
                          FrameError::LENGTH);
    }
    return false;
}

void testPublished() {
    for (const PublishedFrame& source : PUBLISHED) {
        if (!exercisePublished(source)) {
            std::fprintf(stderr, "TL57 fixture failed: %s\n", source.id);
            assert(false);
        }
    }

    // Derived from TL-V02. Correcting only the CRC leaves the count malformed.
    const uint8_t crcOnly[] = {1, 3, 4, 0, 1, 0x99, 0x85};
    assert(calcCrc16(crcOnly, sizeof(crcOnly)) == 0);
    assert(frameError(validateReadResponseExpected(crcOnly, sizeof(crcOnly), {1, 4, 1}), FrameError::BYTE_COUNT));
    const uint8_t twoWords[] = {1, 3, 4, 0, 1, 0, 0, 0xAB, 0xF3};
    uint16_t statusAndAlarm[2] = {};
    std::size_t count = 0;
    assert(parseRegisters(twoWords, sizeof(twoWords), {1, 4, 2}, statusAndAlarm, 2, count));
    assert(count == 2 && statusAndAlarm[0] == 1 && statusAndAlarm[1] == 0);
}

bool in(uint16_t address, uint16_t first, uint16_t last) {
    return address >= first && address <= last;
}

bool isReadWord(uint16_t address) {
    if (in(address, 0x0050, 0x00AF)) return (address - 0x0050) % 6 < 5;
    return in(address, 1, 2) || in(address, 4, 0x000A) || in(address, 0x0010, 0x0015) ||
        in(address, 0x001A, 0x001D) || in(address, 0x001F, 0x0026) || address == 0x0028 ||
        in(address, 0x0030, 0x0038) || in(address, 0x0040, 0x004A) || in(address, 0x00B0, 0x00DF) ||
        in(address, 0x0100, 0x0107) || in(address, 0x0109, 0x0119);
}

bool isWritablePair(uint16_t address) {
    return address == 0x0037 || address == 0x0044 || address == 0x0046 || address == 0x0048 ||
        (in(address, 0x0050, 0x00AA) && (address - 0x0050) % 6 == 0);
}

void testAccess() {
    for (unsigned address = 0; address < 256; ++address) {
        const uint8_t slave = static_cast<uint8_t>(address);
        const bool valid = address >= 1 && address <= 247;
        assert(validateReadRegistersRequest({slave, 1, 1}).isOk() == valid);
        assert(validateWriteSingleRegisterRequest({slave, 0x0036, 100, SingleWrite::SETTING}).isOk() == valid);
        assert(validateWriteMultipleRegistersRequest({slave, 0x0037, 2}).isOk() == valid);
    }

    // Independent address and value oracles from the reviewed table layout.
    unsigned reads = 0, singles = 0, pairs = 0;
    for (uint32_t address = 0; address <= 0xFFFF; ++address) {
        const uint16_t start = static_cast<uint16_t>(address);
        const bool pair = isWritablePair(start);
        const bool setting = isReadWord(start) && in(start, 0x0010, 0x00DF) &&
            !in(start, 0x001F, 0x0021) && start != 0x0028 && !pair &&
            (start == 0 || !isWritablePair(static_cast<uint16_t>(start - 1)));
        reads += isReadWord(start);
        singles += setting;
        pairs += pair;
        assert(validateReadRegistersRequest({1, start, 1}).isOk() == isReadWord(start));
        assert(validateWriteSingleRegisterRequest({1, start, 0xFFFF, SingleWrite::SETTING}).isOk() == setting);
        assert(validateWriteMultipleRegistersRequest({1, start, 2}).isOk() == pair);
        assert(!validateWriteMultipleRegistersRequest({1, start, 1}));
        assert(!validateWriteMultipleRegistersRequest({1, start, 3}));
    }
    assert(reads == 201 && singles == 123 && pairs == 20);
    for (uint16_t start = 0; start <= 0x011A; ++start) {
        bool readable = true;
        for (uint16_t count = 1; count <= 49; ++count) {
            readable = readable && isReadWord(static_cast<uint16_t>(start + count - 1));
            assert(validateReadRegistersRequest({247, start, count}).isOk() == (readable && count <= 48));
        }
    }
    for (const uint16_t half : {uint16_t(8), uint16_t(9), uint16_t(0x0037), uint16_t(0x0038)}) {
        assert(validateReadRegistersRequest({1, half, 1}));
        assert(!validateWriteSingleRegisterRequest({1, half, 1, SingleWrite::SETTING}));
    }
    assert(!validateReadRegistersRequest({1, 0xFFFF, 2}));
    assert(!validateReadRegistersRequest({1, 1, 0xFFFF}));
    assert(!validateWriteMultipleRegistersRequest({1, 0xFFFF, 0xFFFF}));
    assert(!validateWriteSingleRegisterRequest({1, 0x0036, 1, static_cast<SingleWrite>(0xFF)}));
}

void testSpecialWrites() {
    for (uint32_t value = 0; value <= 0xFFFF; ++value) {
        const auto v = static_cast<uint16_t>(value);
        assert(validateWriteSingleRegisterRequest({1, 0x001F, v, SingleWrite::OUTPUT}).isOk() == (v <= 3));
        assert(validateWriteSingleRegisterRequest({1, 0x0020, v, SingleWrite::COMMISSIONING}).isOk() == in(v, 1, 247));
        for (uint16_t reg : {uint16_t(0x0021), uint16_t(0x0028)})
            assert(validateWriteSingleRegisterRequest({1, reg, v, SingleWrite::COMMISSIONING}).isOk() == (v <= 3));
        const bool control = v == 1 || v == 3 || v == 5 || v == 7 || v == 8 || v == 16 || v == 32 || v == 64;
        const bool auxiliary = in(v, 0x0100, 0x0600) && (v & 0xFF) == 0;
        assert(validateWriteSingleRegisterRequest({1, 0x004E, v, SingleWrite::ACTION}).isOk() == control);
        assert(validateWriteSingleRegisterRequest({1, 0x004F, v, SingleWrite::ACTION}).isOk() == auxiliary);
    }
    for (uint16_t reg = 0; reg <= 0x0119; ++reg) {
        assert(validateWriteSingleRegisterRequest({1, reg, 1, SingleWrite::OUTPUT}).isOk() == (reg == 0x001F));
        assert(validateWriteSingleRegisterRequest({1, reg, 1, SingleWrite::COMMISSIONING}).isOk() ==
               (reg == 0x0020 || reg == 0x0021 || reg == 0x0028));
        assert(validateWriteSingleRegisterRequest({1, reg, 1, SingleWrite::ACTION}).isOk() == (reg == 0x004E));
    }
}

void testBuilderBounds() {
    const MultipleWriteRequest req{1, 0x0037, 2};
    const uint16_t pair[] = {0x8000, 0};
    uint8_t output[14];
    std::memset(output, 0xA5, sizeof(output));
    assert(!buildReadRegisters({1, 1, 1}, nullptr, 8));
    assert(!buildReadRegisters({1, 1, 1}, output, 7));
    assert(!buildReadRegisters({1, 0x000A, 2}, output, sizeof(output)));
    assert(!buildWriteSingleRegister({1, 0x004E, 1, SingleWrite::SETTING}, output, sizeof(output)));
    assert(!buildWriteSingleRegister({1, 0x004E, 1, SingleWrite::ACTION}, output, 7));
    assert(!buildWriteMultipleRegisters(req, pair, output, 12));
    assert(!buildWriteMultipleRegisters(req, nullptr, output, sizeof(output)));
    assert(!buildWriteMultipleRegisters(req, pair, nullptr, 13));
    assert(!buildWriteMultipleRegisters({1, 0x0037, 0xFFFF}, pair, output, sizeof(output)));
    assert(std::all_of(output, output + sizeof(output), [](uint8_t b) { return b == 0xA5; }));

    uint16_t storage[8] = {0x1234, 0x5678};
    auto* bytes = reinterpret_cast<uint8_t*>(storage);
    assert(!buildWriteMultipleRegisters(req, storage, bytes, sizeof(storage)));
    assert(!buildWriteMultipleRegisters(req, storage, bytes + 2, sizeof(storage) - 2));
    assert(storage[0] == 0x1234 && storage[1] == 0x5678 && storage[2] == 0);
    assert(buildWriteMultipleRegisters(req, pair, output, sizeof(output)) == 13);
    assert(output[13] == 0xA5 && word(output + 7) == 0x8000 && word(output + 9) == 0);

    assert(expectedReadRegistersLen(0) == 0 && expectedReadRegistersLen(1) == 7);
    assert(expectedReadRegistersLen(48) == MAX_REPLY_LEN && MAX_REPLY_LEN == 101);
    assert(expectedReadRegistersLen(49) == 0 && expectedReadRegistersLen(0xFFFF) == 0);
    assert(expectedWriteMultipleRegistersLen(1) == 0 && expectedWriteMultipleRegistersLen(2) == 13);
    assert(expectedWriteMultipleRegistersLen(3) == 0 && expectedWriteMultipleRegistersLen(0xFFFF) == 0);
    assert(calcCrc16(nullptr, 0) == 0xFFFF && calcCrc16(nullptr, 1) == 0);
    assert(calcCrc16(output, std::numeric_limits<std::size_t>::max()) == 0);
}

void testReadReplies() {
    const ReadRequest read{247, 0x00B0, 48};
    uint8_t reply[102] = {247, 3, 96};
    for (uint8_t i = 0; i < 96; ++i) reply[3 + i] = i;
    seal(reply, 101);
    uint16_t output[49] = {};
    output[48] = 0xA5A5;
    std::size_t count = 0;
    assert(parseRegisters(reply, 101, read, output, 49, count));
    assert(count == 48 && output[48] == 0xA5A5);
    for (uint16_t i = 0; i < count; ++i) assert(output[i] == 2u * i * 256u + 2u * i + 1u);

    const auto rejected = [&](const uint8_t* bytes, std::size_t length, ReadRequest req,
                              FrameError reason) {
        std::fill(output, output + 49, uint16_t(0xA5A5));
        count = 49;
        assert(frameError(parseRegisters(bytes, length, req, output, 49, count), reason));
        assert(count == 0 && std::all_of(output, output + 49, [](uint16_t w) { return w == 0xA5A5; }));
    };
    rejected(reply, 100, read, FrameError::LENGTH);
    rejected(reply, 102, read, FrameError::LENGTH);
    rejected(reply, std::numeric_limits<std::size_t>::max(), read, FrameError::LENGTH);
    rejected(reply, 101, {246, 0x00B0, 48}, FrameError::ADDRESS);
    rejected(reply, 101, {247, 0x00B0, 47}, FrameError::LENGTH);
    reply[1] = 6;
    seal(reply, 101);
    rejected(reply, 101, read, FrameError::FUNCTION);
    reply[1] = 3;
    reply[2] = 94;
    seal(reply, 101);
    rejected(reply, 101, read, FrameError::BYTE_COUNT);
    reply[2] = 96;
    seal(reply, 101);
    reply[100] ^= 1;
    rejected(reply, 101, read, FrameError::CRC);
    seal(reply, 101);

    count = 1;
    assert(parseRegisters(nullptr, 101, read, output, 49, count).code == Err::INVALID_CONFIG && count == 0);
    count = 1;
    assert(parseRegisters(reply, 101, read, nullptr, 49, count).code == Err::INVALID_CONFIG && count == 0);
    count = 1;
    assert(parseRegisters(reply, 101, read, output, 47, count).code == Err::INVALID_CONFIG && count == 0);
    assert(output[0] == 0xA5A5 && output[47] == 0xA5A5);
    assert(validateReadResponseExpected(reply, 101, {247, 0x0050, 48}).code == Err::UNSUPPORTED);

    alignas(uint16_t) uint8_t shared[101];
    std::memcpy(shared, reply, sizeof(shared));
    assert(!parseRegisters(shared, 101, read, reinterpret_cast<uint16_t*>(shared), 48, count));
    assert(count == 0 && std::memcmp(reply, shared, sizeof(shared)) == 0);
    std::size_t alias = 0xA5A5;
    assert(!parseRegisters(reply, 101, read, reinterpret_cast<uint16_t*>(&alias), 48, alias) && alias == 0xA5A5);
    assert(!parseRegisters(reinterpret_cast<const uint8_t*>(&alias), sizeof(alias), read, output, 49, alias));
    assert(alias == 0xA5A5 && output[0] == 0xA5A5);

    // Derived reply with no register echo. Register provenance needs an owner.
    uint8_t one[] = {1, 3, 2, 0x12, 0x34, 0, 0};
    seal(one, sizeof(one));
    assert(validateReadResponseExpected(one, sizeof(one), {1, 8, 1}));
    assert(validateReadResponseExpected(one, sizeof(one), {1, 9, 1}));
    assert(!validateReadResponseExpected(one, sizeof(one), {1, 0x000B, 1}));
}

void testWriteRepliesAndExceptions() {
    const SingleWriteRequest single{1, 0x0036, 100, SingleWrite::SETTING};
    uint8_t echo[] = {1, 6, 0, 0x36, 0, 100, 0, 0};
    seal(echo, sizeof(echo));
    assert(parseWriteSingleRegister(echo, sizeof(echo), single));
    assert(frameError(parseWriteSingleRegister(echo, sizeof(echo), {1, 0x0036, 200, SingleWrite::SETTING}),
                      FrameError::ECHO));
    assert(frameError(parseWriteSingleRegister(echo, sizeof(echo), {1, 0x0035, 100, SingleWrite::SETTING}),
                      FrameError::ECHO));
    assert(frameError(parseWriteMultipleRegisters(echo, sizeof(echo), {1, 0x0037, 2}), FrameError::FUNCTION));
    uint8_t pair[] = {1, 0x10, 0, 0x37, 0, 3, 0, 0};
    seal(pair, sizeof(pair));
    assert(frameError(parseWriteMultipleRegisters(pair, sizeof(pair), {1, 0x0037, 2}), FrameError::ECHO));
    pair[5] = 2;
    seal(pair, sizeof(pair));
    assert(frameError(parseWriteMultipleRegisters(pair, sizeof(pair), {1, 0x0044, 2}), FrameError::ECHO));
    assert(parseWriteMultipleRegisters(pair, sizeof(pair), {1, 0x0037, 2}));

    // Derived checked exception frames. The sources disagree on codes.
    uint8_t exception[] = {1, 0x83, 0xFF, 0, 0, 0};
    seal(exception, 5);
    uint16_t output = 0xAAAA;
    std::size_t count = 1;
    Status status = parseRegisters(exception, 5, {1, 4, 1}, &output, 1, count);
    assert(status.code == Err::EXCEPTION && status.detail == 0xFF && output == 0xAAAA && count == 0);
    assert(frameError(validateReadResponseExpected(exception, 6, {1, 4, 1}), FrameError::LENGTH));
    exception[4] ^= 1;
    assert(frameError(validateReadResponseExpected(exception, 5, {1, 4, 1}), FrameError::CRC));
    exception[1] = 0x86;
    exception[2] = 4;
    seal(exception, 5);
    status = parseWriteSingleRegister(exception, 5, single);
    assert(status.code == Err::EXCEPTION && status.detail == 4);
    assert(frameError(parseWriteMultipleRegisters(exception, 5, {1, 0x0037, 2}), FrameError::FUNCTION));
    exception[1] = 0x90;
    exception[2] = 2;
    seal(exception, 5);
    status = parseWriteMultipleRegisters(exception, 5, {1, 0x0037, 2});
    assert(status.code == Err::EXCEPTION && status.detail == 2);
}

void testSignedPairs() {
    const int32_t min = std::numeric_limits<int32_t>::min();
    const int32_t max = std::numeric_limits<int32_t>::max();
    const struct { int32_t value; uint16_t high, low; } cases[] = {
        // TL-OP p. 8, TL-V04 and TL-V09.
        {1000, 0, 0x03E8}, {-1000, 0xFFFF, 0xFC18},
        // Derived integer boundary values.
        {min, 0x8000, 0}, {max, 0x7FFF, 0xFFFF}, {-1, 0xFFFF, 0xFFFF},
        {-65536, 0xFFFF, 0}, {65536, 1, 0}, {0, 0, 0}, {1, 0, 1},
    };
    for (const auto& test : cases) {
        uint16_t encoded[3] = {0xAAAA, 0xAAAA, 0xAAAA};
        assert(encodeInt32(test.value, encoded, 3));
        assert(encoded[0] == test.high && encoded[1] == test.low && encoded[2] == 0xAAAA);
        const uint16_t literal[] = {test.high, test.low};
        int32_t decoded = 123;
        assert(decodeInt32(literal, 2, decoded) && decoded == test.value);
        assert(decodeInt32(encoded, 2, decoded) && decoded == test.value);
    }
    uint16_t words[2] = {0xAAAA, 0xAAAA};
    assert(!encodeInt32(1, nullptr, 2));
    assert(!encodeInt32(1, words, 1) && words[0] == 0xAAAA && words[1] == 0xAAAA);
    int32_t decoded = 123;
    assert(!decodeInt32(nullptr, 2, decoded) && decoded == 123);
    assert(!decodeInt32(words, 1, decoded) && decoded == 123);
    assert(!decodeInt32(words, 3, decoded) && decoded == 123);
    assert(!decodeInt32(reinterpret_cast<const uint16_t*>(&decoded), 2, decoded) && decoded == 123);
}

} // namespace

int main() {
    testPublished();
    testAccess();
    testSpecialWrites();
    testBuilderBounds();
    testReadReplies();
    testWriteRepliesAndExceptions();
    testSignedPairs();
}
