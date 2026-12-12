// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <array>
#include <cstdint>
#include <optional>

namespace dice::diagnostic {

constexpr bool emptyBadgeItem(std::array<std::uintptr_t, 2> item, bool sentinelsVerified) noexcept
{
    return sentinelsVerified && !item[0] && !item[1];
}

struct Badge {
    std::optional<bool> equipped;
    std::optional<int> type;
    std::optional<int> subtype;
    std::optional<int> rawCounter;
    bool emptyItemHandle = false;
    bool operator==(const Badge&) const = default;
};

struct Cursor {
    bool observed{};
    std::optional<int> id;
    bool operator==(const Cursor&) const = default;
};

struct Sample {
    std::array<Badge, 2> badges;
    Cursor cursor;
    bool operator==(const Sample&) const = default;
};

// Stores only values from an accepted capture. No speculative association
// of an early message with the next session is allowed.
class Publication {
    static constexpr unsigned maxEventsPerSession = 512;
    unsigned session{};
    uint64_t generation{};
    unsigned revision{};
    std::optional<Sample> last;

public:
    bool accept(unsigned observingSession, uint64_t observedGeneration, uint64_t currentGeneration,
                bool coherent, bool baseChanged, const Sample& sample) noexcept
    {
        if (!observingSession || observedGeneration != currentGeneration || !coherent) {
            return false;
        }
        if (session != observingSession || generation != observedGeneration) {
            session = observingSession;
            generation = observedGeneration;
            revision = 0;
            last.reset();
        }
        if (revision >= maxEventsPerSession || (!baseChanged && last == sample)) {
            return false;
        }
        last = sample;
        ++revision;
        return true;
    }

    unsigned version() const noexcept { return revision; }

    bool needsSample(bool baseChanged, const Sample& candidate) const noexcept
    {
        return revision < maxEventsPerSession && (baseChanged || last != candidate);
    }

    void reset() noexcept { *this = {}; }
};

} // namespace dice::diagnostic
