// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <stop_token>
#include <vector>

namespace kcd2::solver {

using Weights = std::array<double, 7>; // Joker, then 1 through 6.
using Points = std::int64_t;
struct Die {
    int id;
    Weights weights;
    bool operator==(const Die&) const = default;
};
struct Face {
    int id;
    int face;
};
enum class Badge {
    none, fortune, wedding, swap, transmute, resurrection, might, birdKing,
    doppelganger, warlord, emperor, tyche, cut, gallows, eye, headstart, defence,
};
enum class Mode { race, finish };
struct Rules {
    Points target = 1500;
    Points playerScore = 0;
    Points opponentScore = 0;
    Badge badge = Badge::none;
    int tier = 3;
    Points specialScore = 0;
    Mode mode = Mode::race;
    bool cancelled = false;
};
struct Limits {
    std::stop_token stop;
    std::uint64_t workBudget = 0; // Zero means unlimited. No approximation on exhaustion.
    std::size_t cacheEntryLimit = 0; // Zero means unlimited.
    std::size_t estimatedCacheByteLimit = 0; // Retained cache estimate, not process RSS.
};
class Interrupted : public std::runtime_error {
public:
    explicit Interrupted(bool cancelled, bool cacheLimit = false);
    bool cancelled() const noexcept { return stopped; }
    bool cacheLimit() const noexcept { return cacheExhausted; }

private:
    bool stopped;
    bool cacheExhausted;
};
enum class ActionKind {
    bust, bank, roll, warlordBank, doubleBank, doubleRoll, extraRoll, resurrect,
    transmute, badgeReroll,
};
struct Action {
    ActionKind kind;
    std::vector<int> ids;
    std::optional<Points> points; // Turn total for banking/ordinary continuation.
    unsigned nextDice;
    bool hotDice;
    std::optional<int> replacement;
    double value;
    std::optional<double> bust;
};
struct Hold {
    std::vector<int> ids;
    Points score;
    std::vector<Weights> remaining;
};
struct Outcome {
    std::vector<std::pair<Weights, int>> faces; // Canonical profiles, without physical IDs.
    double probability;
};
struct Statistics {
    std::uint64_t work = 0;
    std::uint64_t cacheHits = 0;
    std::size_t cacheEntries = 0;
    std::size_t estimatedCacheBytes = 0;
};

class Solver {
public:
    Solver(std::vector<Die> full, Die extra, Rules rules);
    ~Solver();
    Solver(Solver&&) noexcept;
    Solver& operator=(Solver&&) noexcept;

    // Call between queries on the owning worker. Retains caches independent of recorded scores.
    void setRecordedScores(Points player, Points opponent);
    int maxCharges() const noexcept;
    static int defaultDepth(int charges) noexcept;
    Points score(std::span<const int> faces, Limits limits = {});
    std::vector<Hold> holds(std::span<const Face> roll, Limits limits = {});
    std::vector<Outcome> outcomes(std::span<const int> ids, Limits limits = {});
    double bust(std::span<const int> ids, Limits limits = {});
    std::vector<Action> rank(std::span<const Face> roll, Points turn, int charges,
                             int depth, Limits limits = {});
    Statistics statistics() const noexcept;

private:
    class Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace kcd2::solver
