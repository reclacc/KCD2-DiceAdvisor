// SPDX-License-Identifier: GPL-3.0-only
#include "solver.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <iterator>
#include <unordered_map>
#include <utility>

namespace kcd2::solver {
namespace {
using Profile = int;
using Pool = std::vector<Profile>;
using Roll = std::vector<std::pair<Profile, int>>;
using DiceMask = unsigned;
using Histogram = std::array<int, 7>;

template<class Function>
void combinations(unsigned size, unsigned low, unsigned high, Function&& function)
{
    const auto visit = [&](auto&& recurse, unsigned first, unsigned left, DiceMask mask) -> void {
        if (!left) {
            function(mask);
            return;
        }
        for (unsigned index = first; index + left <= size; ++index) {
            recurse(recurse, index + 1, left - 1, mask | (1u << index));
        }
    };
    for (unsigned count = low; count <= std::min(high, size); ++count) {
        visit(visit, 0, count, 0);
    }
}

constexpr int warlordMultiplier[] = {4, 5, 6, 8};

using Packed = std::uint64_t;
struct StrategyKey {
    Packed dice;
    std::uint64_t context;
    bool operator==(const StrategyKey&) const = default;
};

struct StrategyHash {
    std::size_t operator()(const StrategyKey& key) const noexcept
    {
        auto hash = key.dice + 0x9E3779B97F4A7C15ULL * (key.context + 1);
        hash = (hash ^ (hash >> 30)) * 0xBF58476D1CE4E5B9ULL;
        hash = (hash ^ (hash >> 27)) * 0x94D049BB133111EBULL;
        return static_cast<std::size_t>(hash ^ (hash >> 31));
    }
};

Packed pack(const Pool& pool) noexcept
{
    // At most seven profiles, encoded as non-zero 3-bit digits.
    Packed code = 0;
    for (const auto profile : pool) {
        code = (code << 3) | static_cast<Packed>(profile + 1);
    }
    return code;
}

Packed pack(const Roll& roll) noexcept
{
    // Seven faces per profile, 49 non-zero codes, at most seven positions.
    Packed code = 0;
    for (const auto& [profile, face] : roll) {
        code = (code << 6) | static_cast<Packed>(profile * 7 + face + 1);
    }
    return code;
}

std::uint64_t contextKey(Points points, int charges, int depth) noexcept
{
    return (static_cast<std::uint64_t>(points) << 7) |
           (static_cast<std::uint64_t>(charges) << 5) | static_cast<std::uint64_t>(depth);
}
struct Kept {
    Pool remaining;
    Points score;
    DiceMask mask;
};
struct Chance {
    Roll roll;
    double probability;
};
struct Candidate {
    ActionKind kind;
    DiceMask mask;
    std::optional<Points> points;
    unsigned nextDice;
    bool hotDice;
    std::optional<int> replacement;
    double value;
    std::optional<double> bust;
};
using Pattern = std::pair<Points, Histogram>;

void validateWeights(const Weights& weights)
{
    const double total = std::accumulate(weights.begin(), weights.end(), 0.0);
    if (!std::isfinite(total) || total <= 0 ||
        std::any_of(weights.begin(), weights.end(), [](double weight) {
            return !std::isfinite(weight) || weight < 0;
        })) {
        throw std::invalid_argument("invalid die weights");
    }
}
} // namespace

Interrupted::Interrupted(bool cancelled, bool cacheLimit)
    : std::runtime_error(cancelled ? "calculation cancelled" :
                         cacheLimit ? "cache entry limit reached" : "work budget exhausted"),
      stopped(cancelled), cacheExhausted(cacheLimit)
{
}

class Solver::Impl {
public:
    Impl(std::vector<Die> full, Die extra, Rules rules) : rules(rules)
    {
        if (full.size() != 6 || rules.target <= 0 || rules.playerScore < 0 ||
            rules.playerScore >= rules.target || rules.opponentScore < 0 ||
            rules.opponentScore >= rules.target || rules.tier < 1 || rules.tier > 3 ||
            rules.target > 1'000'000'000 || rules.specialScore > 1'000'000'000 ||
            (rules.mode != Mode::race && rules.mode != Mode::finish) ||
            rules.badge < Badge::none || rules.badge > Badge::defence) {
            throw std::invalid_argument("invalid full set or match rules");
        }
        gap = rules.target - rules.playerScore;
        rivalGap = rules.target - rules.opponentScore;
        if (this->rules.cancelled) {
            this->rules.badge = Badge::none;
        }
        switch (this->rules.badge) {
        case Badge::cut: this->rules.tier = 1; break;
        case Badge::gallows: case Badge::birdKing: this->rules.tier = 2; break;
        case Badge::eye: case Badge::emperor: case Badge::tyche: case Badge::wedding:
            this->rules.tier = 3;
            break;
        default: break;
        }
        if (this->rules.badge == Badge::swap && this->rules.tier == 1) {
            throw std::invalid_argument("Swap-out requires silver or gold");
        }
        for (const auto& die : full) {
            validateWeights(die.weights);
            profiles.push_back(die.weights);
        }
        validateWeights(extra.weights);
        profiles.push_back(extra.weights);
        std::sort(profiles.begin(), profiles.end());
        profiles.erase(std::unique(profiles.begin(), profiles.end()), profiles.end());
        const auto addDie = [this](const Die& die) {
            const auto profile = static_cast<Profile>(
                std::lower_bound(profiles.begin(), profiles.end(), die.weights) - profiles.begin());
            if (!byId.emplace(die.id, profile).second) {
                throw std::invalid_argument("duplicate die ID");
            }
            return profile;
        };
        for (const auto& die : full) {
            fullPool.push_back(addDie(die));
        }
        std::sort(fullPool.begin(), fullPool.end());
        extraProfile = addDie(extra);

        const auto add = [this](Points points, std::initializer_list<int> faces) {
            Histogram histogram{};
            for (const int face : faces) {
                ++histogram[face];
            }
            patterns.emplace_back(points, histogram);
        };
        add(100, {1});
        add(50, {5});
        add(500, {1, 2, 3, 4, 5});
        add(750, {2, 3, 4, 5, 6});
        add(1500, {1, 2, 3, 4, 5, 6});
        if (this->rules.badge == Badge::cut || this->rules.badge == Badge::gallows ||
            this->rules.badge == Badge::eye) {
            if (rules.specialScore <= 0) {
                throw std::invalid_argument("formation requires positive special score");
            }
            switch (this->rules.badge) {
            case Badge::cut: add(rules.specialScore, {3, 5}); break;
            case Badge::gallows: add(rules.specialScore, {4, 5, 6}); break;
            case Badge::eye: add(rules.specialScore, {1, 3, 5}); break;
            default: break;
            }
        }
        for (int face = 1; face <= 6; ++face) {
            Points base = face == 1 ? 1000 : face * 100;
            if (this->rules.badge == Badge::emperor && face == 1) {
                base *= 3;
            }
            if (this->rules.badge == Badge::tyche && face == 6) {
                base *= 2;
            }
            for (int count = 3; count <= 7; ++count) {
                Histogram histogram{};
                histogram[face] = count;
                patterns.emplace_back(base * (Points{1} << (count - 3)), histogram);
            }
        }
    }

    int maxCharges() const noexcept
    {
        switch (rules.badge) {
        case Badge::resurrection: case Badge::might: case Badge::doppelganger: return rules.tier;
        case Badge::birdKing: return 2;
        case Badge::fortune: case Badge::swap: case Badge::wedding: case Badge::transmute:
        case Badge::warlord: return 1;
        default: return 0;
        }
    }

    void begin(Limits newLimits)
    {
        limits = newLimits;
        stats = {};
        checkpoint();
    }

    Statistics statistics() const noexcept
    {
        auto result = stats;
        result.cacheEntries = scores.size() + kept.size() + chances.size() + busts.size() +
                              futures.size() + values.size() + bestScores.size() + badgeValues.size();
        result.estimatedCacheBytes = estimatedCacheBytes;
        return result;
    }

    template<class Table>
    static constexpr std::size_t estimatedNodeBytes = sizeof(typename Table::value_type) + 64;

    template<class Table>
    void accountCacheInsert(const Table&, std::size_t vectorBytes = 0)
    {
        const auto next = estimatedCacheBytes + estimatedNodeBytes<Table> + vectorBytes;
        if ((limits.cacheEntryLimit && statistics().cacheEntries >= limits.cacheEntryLimit) ||
            (limits.estimatedCacheByteLimit && next > limits.estimatedCacheByteLimit)) {
            throw Interrupted(false, true);
        }
        estimatedCacheBytes = next;
    }

    template<class Table>
    void releaseStrategyCache(Table& table)
    {
        estimatedCacheBytes -= table.size() * estimatedNodeBytes<Table>;
        Table{}.swap(table);
    }

    void checkpoint()
    {
        if (limits.stop.stop_requested()) {
            throw Interrupted(true);
        }
        if (limits.workBudget && stats.work >= limits.workBudget) {
            throw Interrupted(false);
        }
        ++stats.work;
    }

    Roll makeRoll(std::span<const Face> faces) const
    {
        Roll roll;
        std::vector<int> ids;
        for (const auto& die : faces) {
            const auto at = byId.find(die.id);
            if (at == byId.end() || die.face < 0 || die.face > 6 ||
                std::find(ids.begin(), ids.end(), die.id) != ids.end()) {
                throw std::invalid_argument("invalid roll ID or face");
            }
            ids.push_back(die.id);
            roll.emplace_back(at->second, die.face);
        }
        return roll;
    }

    Pool makePool(std::span<const int> ids) const
    {
        std::vector<Face> faces;
        for (int id : ids) {
            faces.push_back({id, 1});
        }
        Pool pool;
        for (const auto& entry : makeRoll(faces)) {
            pool.push_back(entry.first);
        }
        std::sort(pool.begin(), pool.end());
        return pool;
    }

    Points score(Histogram histogram)
    {
        checkpoint();
        if (auto at = scores.find(histogram); at != scores.end()) {
            ++stats.cacheHits;
            return at->second;
        }

        const int naturalCount = std::accumulate(histogram.begin() + 1, histogram.end(), 0);
        if (!naturalCount) {
            return histogram[0] ? -1 : 0;
        }
        Points best = -1;
        for (const auto& [points, pattern] : patterns) {
            Histogram remaining = histogram;
            const auto assign = [&](auto&& recurse, int face, int wild, int used) -> void {
                if (face == 7) {
                    if (used && wild <= histogram[0]) {
                        remaining[0] = histogram[0] - wild;
                        const auto tail = score(remaining);
                        if (tail >= 0) {
                            best = std::max(best, points + tail);
                        }
                    }
                    return;
                }
                const int minimum = std::max(0, pattern[face] - (histogram[0] - wild));
                const int maximum = std::min(pattern[face], histogram[face]);
                for (int matched = minimum; matched <= maximum; ++matched) {
                    remaining[face] = histogram[face] - matched;
                    recurse(recurse, face + 1, wild + pattern[face] - matched, used + matched);
                }
            };
            assign(assign, 1, 0, 0);
        }
        accountCacheInsert(scores);
        scores.emplace(histogram, best);
        return best;
    }

    const std::vector<Kept>& holds(const Roll& roll)
    {
        checkpoint();
        if (auto at = kept.find(pack(roll)); at != kept.end()) {
            ++stats.cacheHits;
            return at->second;
        }
        std::vector<Kept> result;
        std::unordered_map<Packed, std::size_t> index;
        combinations(static_cast<unsigned>(roll.size()), 1, 7, [&](DiceMask mask) {
            Histogram faces{};
            Pool left;
            for (unsigned i = 0; i < roll.size(); ++i) {
                if (mask & (1u << i)) {
                    ++faces[roll[i].second];
                } else {
                    left.push_back(roll[i].first);
                }
            }
            const auto points = score(faces);
            if (points <= 0) {
                return;
            }
            std::sort(left.begin(), left.end());
            auto [at, inserted] = index.try_emplace(pack(left), result.size());
            if (inserted) {
                result.push_back({std::move(left), points, mask});
            } else if (points > result[at->second].score) {
                result[at->second] = {std::move(left), points, mask};
            }
        });
        std::size_t vectorBytes = result.capacity() * sizeof(Kept);
        for (const auto& option : result) {
            vectorBytes += option.remaining.capacity() * sizeof(Profile);
        }
        accountCacheInsert(kept, vectorBytes);
        return kept.emplace(pack(roll), std::move(result)).first->second;
    }

    const std::vector<Chance>& outcomes(const Pool& pool)
    {
        checkpoint();
        if (auto at = chances.find(pack(pool)); at != chances.end()) {
            ++stats.cacheHits;
            return at->second;
        }
        if (pool.empty()) {
            accountCacheInsert(chances, sizeof(Chance));
            return chances.emplace(pack(pool), std::vector<Chance>{{{}, 1.0}}).first->second;
        }
        Pool prefix = pool;
        const Profile profile = prefix.back();
        prefix.pop_back();
        const auto& weights = profiles[profile];
        const double total = std::accumulate(weights.begin(), weights.end(), 0.0);
        std::vector<Chance> result;
        std::unordered_map<Packed, std::size_t> index;
        for (const auto& [roll, probability] : outcomes(prefix)) {
            checkpoint();
            for (int face = 0; face <= 6; ++face) {
                if (weights[face] == 0) {
                    continue;
                }
                Roll next = roll;
                next.insert(std::upper_bound(next.begin(), next.end(), std::pair{profile, face}),
                            {profile, face});
                const auto [at, inserted] = index.try_emplace(pack(next), result.size());
                const double amount = probability * weights[face] / total;
                if (inserted) {
                    result.push_back({std::move(next), amount});
                } else {
                    result[at->second].probability += amount;
                }
            }
        }
        std::size_t vectorBytes = result.capacity() * sizeof(Chance);
        for (const auto& entry : result) {
            vectorBytes += entry.roll.capacity() * sizeof(Roll::value_type);
        }
        accountCacheInsert(chances, vectorBytes);
        return chances.emplace(pack(pool), std::move(result)).first->second;
    }

    Points bestScore(const Roll& roll)
    {
        Histogram faces{};
        for (const auto& entry : roll) {
            ++faces[entry.second];
        }
        return bestScore(faces);
    }

    Points bestScore(Histogram faces)
    {
        checkpoint();
        if (auto at = bestScores.find(faces); at != bestScores.end()) {
            ++stats.cacheHits;
            return at->second;
        }
        // Terminal bank utility depends on a maximum over all legal subsets.
        // Distribution profiles only affect which roll follows a hold.
        Points best = std::max<Points>(0, score(faces));
        for (auto& count : faces) {
            if (count) {
                --count;
                best = std::max(best, bestScore(faces));
                ++count;
            }
        }
        accountCacheInsert(bestScores);
        return bestScores.emplace(faces, best).first->second;
    }
    double bust(const Pool& pool)
    {
        checkpoint();
        if (auto at = busts.find(pack(pool)); at != busts.end()) {
            ++stats.cacheHits;
            return at->second;
        }
        double risk = 0;
        for (const auto& [roll, probability] : outcomes(pool)) {
            if (bestScore(roll) == 0) {
                risk += probability;
            }
        }
        accountCacheInsert(busts);
        return busts.emplace(pack(pool), risk).first->second;
    }

    double bank(Points points) const noexcept
    {
        if (points >= gap) {
            return 1;
        }
        if (rules.mode == Mode::finish) {
            return 0;
        }
        return static_cast<double>(rivalGap) / static_cast<double>(rivalGap + gap - points + 350);
    }

    double future(const Pool& pool, Points points, int charges, int depth)
    {
        checkpoint();
        const StrategyKey key{pack(pool), contextKey(points, charges, depth)};
        if (auto at = futures.find(key); at != futures.end()) {
            ++stats.cacheHits;
            return at->second;
        }
        double result = 0;
        for (const auto& [roll, probability] : outcomes(pool)) {
            result += probability * value(roll, points, charges, depth);
        }
        accountCacheInsert(futures);
        return futures.emplace(std::move(key), result).first->second;
    }

    double value(const Roll& roll, Points points, int charges, int depth)
    {
        checkpoint();
        if (!depth && (!charges || rules.badge == Badge::warlord)) {
            const Points best = bestScore(roll);
            const Points total = best ? points + best : 0;
            return bank(charges ? total * warlordMultiplier[rules.tier] / 4 : total);
        }
        const StrategyKey key{pack(roll), contextKey(points, charges, depth)};
        if (auto at = values.find(key); at != values.end()) {
            ++stats.cacheHits;
            return at->second;
        }
        double best = 0;
        actions(roll, points, charges, depth, false, [&](Candidate action) {
            best = std::max(best, action.value);
        });
        accountCacheInsert(values);
        return values.emplace(std::move(key), best).first->second;
    }

    double badgeFuture(const Roll& keep, const Pool& pool, Points points, int charges, int depth)
    {
        checkpoint();
        // Keep and pool are disjoint, together at most seven dice. Keep takes 42
        // bits, pool 21. Same pair means the same subsequent chance distribution.
        const StrategyKey key{pack(keep) | (pack(pool) << 42),
                              contextKey(points, charges, depth)};
        if (auto at = badgeValues.find(key); at != badgeValues.end()) {
            ++stats.cacheHits;
            return at->second;
        }
        double expected = 0;
        Roll edited;
        edited.reserve(keep.size() + pool.size());
        for (const auto& [fresh, probability] : outcomes(pool)) {
            edited.clear();
            std::merge(keep.begin(), keep.end(), fresh.begin(), fresh.end(), std::back_inserter(edited));
            expected += probability * value(edited, points, charges, depth);
        }
        accountCacheInsert(badgeValues);
        return badgeValues.emplace(key, expected).first->second;
    }
    void actions(const Roll& roll, Points points, int charges, int depth, bool reportRisk, const auto& emit)
    {
        checkpoint();
        const auto riskFor = [&](const Pool& pool) -> std::optional<double> {
            return reportRisk ? std::optional{bust(pool)} : std::nullopt;
        };
        const auto& options = holds(roll);
        if (options.empty()) {
            emit(Candidate{ActionKind::bust, 0, 0, 0, false, {}, bank(0), 1.0});
        }
        for (const auto& option : options) {
            const bool hot = option.remaining.empty();
            const auto& pool = hot ? fullPool : option.remaining;
            const auto count = static_cast<unsigned>(pool.size());
            const auto total = points + option.score;
            emit(Candidate{ActionKind::bank, option.mask, total, 0, false, {}, bank(total), {}});
            if (depth && total < gap) {
                emit(Candidate{ActionKind::roll, option.mask, total, count, hot, {},
                               future(pool, total, charges, depth - 1), riskFor(pool)});
            }
            if (charges && rules.badge == Badge::warlord) {
                const auto boosted = total * warlordMultiplier[rules.tier] / 4;
                emit(Candidate{ActionKind::warlordBank, option.mask, boosted, 0, false, {}, bank(boosted), {}});
            }
            if (charges && rules.badge == Badge::doppelganger) {
                const auto doubled = points + 2 * option.score;
                emit(Candidate{ActionKind::doubleBank, option.mask, doubled, 0, false, {}, bank(doubled), {}});
                if (depth && doubled < gap) {
                    emit(Candidate{ActionKind::doubleRoll, option.mask, doubled, count, hot, {},
                                   future(pool, doubled, charges - 1, depth - 1), riskFor(pool)});
                }
            }
            if (depth && charges && (rules.badge == Badge::might || rules.badge == Badge::birdKing) &&
                total < gap) {
                Pool larger = pool;
                larger.insert(std::upper_bound(larger.begin(), larger.end(), extraProfile), extraProfile);
                emit(Candidate{ActionKind::extraRoll, option.mask, total, count + 1, hot, {},
                               future(larger, total, charges - 1, depth - 1), riskFor(larger)});
            }
        }
        if (!charges) {
            return;
        }
        if (rules.badge == Badge::resurrection && options.empty()) {
            Pool pool;
            for (const auto& [profile, face] : roll) {
                pool.push_back(profile);
            }
            std::sort(pool.begin(), pool.end());
            emit(Candidate{ActionKind::resurrect, 0, points, static_cast<unsigned>(pool.size()), false, {},
                           future(pool, points, charges - 1, depth), riskFor(pool)});
        }
        if (rules.badge == Badge::transmute) {
            constexpr int replacements[] = {0, 3, 5, 1};
            const int replacement = replacements[rules.tier];
            for (unsigned i = 0; i < roll.size(); ++i) {
                if (roll[i].second != replacement) {
                    auto edited = roll;
                    edited[i].second = replacement;
                    std::sort(edited.begin(), edited.end());
                    emit(Candidate{ActionKind::transmute, 1u << i, {}, 0, false, replacement,
                                   value(edited, points, charges - 1, depth), {}});
                }
            }
        }
        if (rules.badge == Badge::fortune || rules.badge == Badge::wedding || rules.badge == Badge::swap) {
            unsigned high = rules.badge == Badge::wedding ? 3 : rules.tier;
            unsigned low = 1;
            if (rules.badge == Badge::swap) {
                low = high = rules.tier == 3 ? 2 : 1;
            }
            combinations(static_cast<unsigned>(roll.size()), low, high, [&](DiceMask mask) {
                Pool pool;
                Roll keep;
                int first = -1;
                for (unsigned i = 0; i < roll.size(); ++i) {
                    if (mask & (1u << i)) {
                        if (rules.badge == Badge::swap && first != -1 && first != roll[i].second) {
                            return;
                        }
                        first = roll[i].second;
                        pool.push_back(roll[i].first);
                    } else {
                        keep.push_back(roll[i]);
                    }
                }
                std::sort(pool.begin(), pool.end());
                std::sort(keep.begin(), keep.end());
                const double expected = badgeFuture(keep, pool, points, charges - 1, depth);
                double risk = 0;
                if (reportRisk) {
                    Roll edited;
                    edited.reserve(keep.size() + pool.size());
                    for (const auto& [fresh, probability] : outcomes(pool)) {
                        edited.clear();
                        std::merge(keep.begin(), keep.end(), fresh.begin(), fresh.end(),
                                   std::back_inserter(edited));
                        if (bestScore(edited) == 0) {
                            risk += probability;
                        }
                    }
                }
                emit(Candidate{ActionKind::badgeReroll, mask, {}, static_cast<unsigned>(pool.size()),
                               false, {}, expected, reportRisk ? std::optional{risk} : std::nullopt});
            });
        }
    }

    std::vector<Weights> expand(const Pool& pool) const
    {
        std::vector<Weights> result;
        for (const auto profile : pool) {
            result.push_back(profiles[profile]);
        }
        return result;
    }

    Rules rules;
    std::vector<Weights> profiles;
    std::map<int, Profile> byId;
    Pool fullPool;
    Profile extraProfile{};
    void setRecordedScores(Points player, Points opponent)
    {
        if (player < 0 || player >= rules.target || opponent < 0 || opponent >= rules.target) {
            throw std::invalid_argument("invalid recorded score");
        }
        if (player == rules.playerScore && opponent == rules.opponentScore) {
            return;
        }
        rules.playerScore = player;
        rules.opponentScore = opponent;
        gap = rules.target - player;
        rivalGap = rules.target - opponent;
        releaseStrategyCache(futures);
        releaseStrategyCache(values);
        releaseStrategyCache(badgeValues);
    }

    Points gap{};
    Points rivalGap{};
    std::vector<Pattern> patterns;
    Limits limits;
    Statistics stats;
    std::size_t estimatedCacheBytes = 0;
    std::map<Histogram, Points> scores;
    std::map<Histogram, Points> bestScores;
    std::unordered_map<Packed, std::vector<Kept>> kept;
    std::unordered_map<Packed, std::vector<Chance>> chances;
    std::unordered_map<Packed, double> busts;
    std::unordered_map<StrategyKey, double, StrategyHash> futures;
    std::unordered_map<StrategyKey, double, StrategyHash> values;
    std::unordered_map<StrategyKey, double, StrategyHash> badgeValues;
};

Solver::Solver(std::vector<Die> full, Die extra, Rules rules)
    : impl(std::make_unique<Impl>(std::move(full), extra, rules)) {}
Solver::~Solver() = default;
Solver::Solver(Solver&&) noexcept = default;
Solver& Solver::operator=(Solver&&) noexcept = default;

int Solver::maxCharges() const noexcept { return impl->maxCharges(); }
int Solver::defaultDepth(int charges) noexcept { return charges ? 2 : 5; }
Statistics Solver::statistics() const noexcept { return impl->statistics(); }

void Solver::setRecordedScores(Points player, Points opponent)
{
    impl->setRecordedScores(player, opponent);
}

Points Solver::score(std::span<const int> faces, Limits limits)
{
    if (faces.size() > 7) {
        throw std::invalid_argument("too many faces");
    }
    Histogram histogram{};
    for (const int face : faces) {
        if (face < 0 || face > 6) {
            throw std::invalid_argument("invalid face");
        }
        ++histogram[face];
    }
    impl->begin(limits);
    return impl->score(histogram);
}

std::vector<Hold> Solver::holds(std::span<const Face> roll, Limits limits)
{
    impl->begin(limits);
    std::vector<Hold> result;
    for (const auto& entry : impl->holds(impl->makeRoll(roll))) {
        Hold hold{{}, entry.score, impl->expand(entry.remaining)};
        for (unsigned i = 0; i < roll.size(); ++i) {
            if (entry.mask & (1u << i)) {
                hold.ids.push_back(roll[i].id);
            }
        }
        result.push_back(std::move(hold));
    }
    return result;
}

std::vector<Outcome> Solver::outcomes(std::span<const int> ids, Limits limits)
{
    impl->begin(limits);
    std::vector<Outcome> result;
    for (const auto& entry : impl->outcomes(impl->makePool(ids))) {
        impl->checkpoint();
        Outcome outcome{{}, entry.probability};
        for (const auto& [profile, face] : entry.roll) {
            outcome.faces.emplace_back(impl->profiles[profile], face);
        }
        result.push_back(std::move(outcome));
    }
    return result;
}

double Solver::bust(std::span<const int> ids, Limits limits)
{
    impl->begin(limits);
    return impl->bust(impl->makePool(ids));
}

std::vector<Action> Solver::rank(std::span<const Face> roll, Points turn, int charges, int depth, Limits limits)
{
    if (roll.empty() || turn < 0 || turn > 1'000'000'000 || charges < 0 ||
        charges > maxCharges() || depth < 0 || depth > 30) {
        throw std::invalid_argument("invalid roll, turn score, charges, or depth");
    }
    impl->begin(limits);
    std::vector<Action> result;
    impl->actions(impl->makeRoll(roll), turn, charges, depth, true, [&](const Candidate& candidate) {
        Action action{candidate.kind, {}, candidate.points, candidate.nextDice, candidate.hotDice,
                      candidate.replacement, candidate.value, candidate.bust};
        for (unsigned i = 0; i < roll.size(); ++i) {
            if (candidate.mask & (1u << i)) {
                action.ids.push_back(roll[i].id);
            }
        }
        result.push_back(std::move(action));
    });
    std::stable_sort(result.begin(), result.end(), [](const Action& left, const Action& right) {
        return left.value > right.value;
    });
    return result;
}

} // namespace kcd2::solver
