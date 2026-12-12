// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <atomic>
#include <cstdint>

namespace dice {

class ObservationGate {
    // Low half counts live hook calls. The high half changes at each entry,
    // including entries that complete before an older callback checks its ticket.
    static constexpr uint64_t entry = (uint64_t{1} << 32) + 1;
    std::atomic<uint64_t> callbacks{0};
    std::atomic<uint64_t> invalidations{0};
    std::atomic<uint64_t> callbackOverlaps{0};
    std::atomic<uint64_t> busyObservations{0};
    std::atomic_flag observing{};

public:
    class Call {
        ObservationGate& gate;
        const uint64_t ticket;
        const uint64_t generation;

    public:
        explicit Call(ObservationGate& owner) noexcept
            : gate(owner), ticket(gate.callbacks.fetch_add(entry) + entry),
              generation(gate.generation())
        {
            if (static_cast<uint32_t>(ticket) != 1) {
                gate.callbackOverlaps.fetch_add(1, std::memory_order_relaxed);
            }
        }

        Call(const Call&) = delete;
        Call& operator=(const Call&) = delete;
        ~Call() { gate.callbacks.fetch_sub(1); }

        bool current() const noexcept
        {
            return static_cast<uint32_t>(ticket) == 1 &&
                   gate.callbacks.load() == ticket && generation == gate.generation();
        }

        uint64_t resetGeneration() const noexcept { return generation; }
    };

    class Lease {
        ObservationGate& gate;
        const bool acquired;

    public:
        explicit Lease(ObservationGate& owner) noexcept
            : gate(owner), acquired(!gate.observing.test_and_set(std::memory_order_acquire)) {}
        Lease(const Lease&) = delete;
        Lease& operator=(const Lease&) = delete;
        ~Lease()
        {
            if (acquired) {
                gate.observing.clear(std::memory_order_release);
            }
        }

        explicit operator bool() const noexcept { return acquired; }
    };

    uint64_t callbackStamp() const noexcept { return callbacks.load(); }

    void invalidate() noexcept { invalidations.fetch_add(1); }
    uint64_t generation() const noexcept { return invalidations.load(); }
    void countBusyObservation() noexcept { busyObservations.fetch_add(1, std::memory_order_relaxed); }
    uint64_t overlaps() const noexcept { return callbackOverlaps.load(std::memory_order_relaxed); }
    uint64_t busy() const noexcept { return busyObservations.load(std::memory_order_relaxed); }
};

} // namespace dice
