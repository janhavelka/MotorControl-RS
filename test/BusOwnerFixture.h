// SPDX-License-Identifier: MIT
#pragma once
#include "../examples/common/RtuBusOwner.h"
#include <algorithm>
#include <cassert>
#include <limits>
#include <vector>

namespace BusOwnerFixture {
using namespace MotorControlRSExample::Rtu;
// Native-only fake storage. Wire timestamps are independent of service times.
struct Fake {
    uint64_t now = 0, txEnd = 0, through = std::numeric_limits<uint64_t>::max();
    uint32_t txWidth = 0, releaseWidth = 0;
    uint64_t releaseDelay = 20;
    unsigned writes = 0, reads = 0, assertions = 0, releases = 0;
    std::size_t next = 0, accept = MAX_FRAME;
    bool pending = false, txBusy = false, writeError = false, releaseError = false;
    std::vector<RxByte> input;
    std::vector<std::vector<uint8_t> > sent;
    static bool direction(void* p, bool enable) {
        Fake& f = *static_cast<Fake*>(p);
        if (enable) ++f.assertions; else ++f.releases;
        return enable || !f.releaseError;
    }
    static WriteResult write(void* p, const uint8_t* bytes, std::size_t count) {
        Fake& f = *static_cast<Fake*>(p);
        ++f.writes;
        const std::size_t n = std::min(count, f.accept);
        f.sent.push_back(std::vector<uint8_t>(bytes, bytes + n));
        f.txEnd = f.now + n * 100;
        return WriteResult(n, f.writeError);
    }
    static TxState tx(void* p, uint64_t now, TxObservation& out) {
        Fake& f = *static_cast<Fake*>(p);
        if (f.txBusy || now < f.txEnd + (f.writes ? f.releaseDelay : 0)) return TxState::BUSY;
        out.endedUs = f.txEnd;
        out.uncertaintyUs = f.txWidth;
        if (f.writes) {
            out.released = true;
            out.releasedUs = f.txEnd + f.releaseDelay;
            out.releaseUncertaintyUs = f.releaseWidth;
        }
        return TxState::IDLE;
    }
    static ReadState read(void* p, uint64_t now, RxByte& byte, uint64_t& watermark) {
        Fake& f = *static_cast<Fake*>(p);
        ++f.reads;
        if (f.pending) return ReadState::PENDING;
        watermark = std::min(now, f.through);
        if (f.next < f.input.size()) {
            const RxByte& b = f.input[f.next];
            if (b.endUs <= watermark) { byte = b; ++f.next; return ReadState::BYTE; }
            watermark = std::min(watermark, b.startUs);
        }
        return ReadState::EMPTY;
    }
    void bytes(const std::vector<uint8_t>& bytes, uint64_t at, uint32_t width = 0) {
        for (uint8_t value : bytes) {
            RxByte b;
            b.startUs = at; b.endUs = at + 100; b.value = value;
            b.uncertaintyUs = width;
            input.push_back(b); at += 100;
        }
    }
};
inline Port port(Fake& f) {
    Port p; p.context = &f; p.setTransmit = Fake::direction; p.write = Fake::write;
    p.txState = Fake::tx; p.read = Fake::read; return p;
}
inline Timing timing() {
    Timing t; t.gap15Us = 150; t.gap35Us = 350; t.setupUs = 10; t.holdUs = 20;
    t.busTimeoutUs = 100000; t.txTimeoutUs = 100000; t.captureTimeoutUs = 15000; return t;
}
inline Storage runnerStorage(uint8_t* tx, uint8_t* rx, std::size_t txCapacity, std::size_t rxCapacity) {
    Storage s; s.tx = tx; s.rx = rx; s.txCapacity = txCapacity; s.rxCapacity = rxCapacity; return s;
}
inline BusStorage busStorage(PendingSlot* p, ResultSlot* r, std::size_t pn, std::size_t rn, ProducerSlot* producers) {
    BusStorage s; s.pending = p; s.results = r; s.pendingCapacity = pn; s.resultCapacity = rn;
    s.producers = producers; s.producerCapacity = 1; return s;
}
struct Rig {
    Fake fake;
    uint8_t tx[MAX_FRAME] = {}, rx[MAX_FRAME] = {};
    PendingSlot pendingSlots[4]; ResultSlot resultSlots[6]; ProducerSlot producers[1];
    Runner runner; BusOwner owner;
    Rig(std::size_t pendingCapacity = 4, std::size_t resultCapacity = 6,
        std::size_t txCapacity = MAX_FRAME, std::size_t rxCapacity = MAX_FRAME)
        : runner(port(fake), runnerStorage(tx, rx, txCapacity, rxCapacity), timing()),
          owner(runner, busStorage(pendingSlots, resultSlots, pendingCapacity, resultCapacity, producers)) {}
    void service(uint64_t at, unsigned count = 1) {
        fake.now = at;
        for (unsigned i = 0; i < count; ++i) owner.service(at);
    }
    void send(uint64_t start = 1000) {
        service(start); service(start + 350); service(start + 360);
    }
};
// Independent bit-wise reflected CRC for reply fixtures; builders are production.
inline void crc(std::vector<uint8_t>& frame) {
    uint16_t sum = 0xFFFF;
    for (uint8_t value : frame) {
        sum ^= value;
        for (unsigned bit = 0; bit < 8; ++bit)
            sum = static_cast<uint16_t>((sum >> 1) ^ ((sum & 1) ? 0xA001 : 0));
    }
    frame.reserve(frame.size() + 2);
    frame.push_back(static_cast<uint8_t>(sum));
    frame.push_back(static_cast<uint8_t>(sum >> 8));
}
inline RequestId admit(Rig& rig, const BusRequest& request, uint64_t at = 1000) {
    RequestId id; assert(rig.owner.admit(request, at, id) == BusAdmission::ACCEPTED); return id;
}
inline const Completion& done(Rig& rig, const RequestId& id) {
    const Completion* completion = rig.owner.result(id); assert(completion); return *completion;
}
} // namespace BusOwnerFixture
