// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <atomic>
#include <cstdint>
#include <optional>

namespace kcd2::integration {

// Offline contract for a producer that already observes every relevant writer.
// Equality of the game data never restores a ticket.
class ValidityFence {
    using Word = std::uint64_t;
    static constexpr Word writerMask = 0xffff;
    static constexpr Word epochStep = writerMask + 1;
    static constexpr Word retired = UINT64_MAX;
    std::atomic<Word> stamp{0};

    void advance(bool writer) noexcept
    {
        auto previous = stamp.load();
        while (previous != retired) {
            const bool saturated = previous >= retired - epochStep ||
                (writer && (previous & writerMask) == writerMask);
            const auto next = saturated ? retired : previous + epochStep + (writer ? 1 : 0);
            if (stamp.compare_exchange_weak(previous, next)) {
                return;
            }
        }
    }

    void leave() noexcept
    {
        auto previous = stamp.load();
        while (previous != retired && !stamp.compare_exchange_weak(previous, previous - 1)) {}
    }

public:
    using Ticket = Word;

    class Mutation {
        ValidityFence& fence;

    public:
        explicit Mutation(ValidityFence& fence) noexcept : fence(fence) { fence.advance(true); }
        ~Mutation() { fence.leave(); }
        Mutation(const Mutation&) = delete;
        Mutation& operator=(const Mutation&) = delete;
    };

    void invalidate() noexcept { advance(false); }

    std::optional<Ticket> capture() const noexcept
    {
        const auto value = stamp.load();
        return value != retired && !(value & writerMask) ? std::optional<Ticket>{value} : std::nullopt;
    }

    bool current(Ticket ticket) const noexcept
    {
        const auto captured = capture();
        return captured && *captured == ticket;
    }
};

} // namespace kcd2::integration
