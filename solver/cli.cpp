// SPDX-License-Identifier: GPL-3.0-only
#include "solver.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>

using namespace kcd2::solver;

namespace {
using Clock = std::chrono::steady_clock;
std::atomic<Clock::rep> stopRequestedAt{0};
std::optional<double> stopReactionMs;
template<class T>
T read()
{
    T value{};
    if (!(std::cin >> value)) {
        throw std::invalid_argument("invalid or missing input token");
    }
    return value;
}

template<class T, class Function>
void array(const T& values, Function emit)
{
    std::cout << '[';
    bool first = true;
    for (const auto& value : values) {
        if (!first) {
            std::cout << ',';
        }
        first = false;
        emit(value);
    }
    std::cout << ']';
}

const auto number = [](auto value) { std::cout << value; };

template<class T>
void optional(const std::optional<T>& value)
{
    if (value) {
        number(*value);
    } else {
        std::cout << "null";
    }
}

Die readDie()
{
    Die die{};
    die.id = read<int>();
    for (auto& weight : die.weights) {
        weight = read<double>();
    }
    return die;
}

unsigned count(unsigned maximum)
{
    const auto size = read<unsigned>();
    if (size > maximum) {
        throw std::invalid_argument("invalid item count");
    }
    return size;
}

void actions(const std::vector<Action>& result)
{
    array(result, [](const Action& action) {
        std::cout << "{\"kind\":" << static_cast<int>(action.kind) << ",\"ids\":";
        array(action.ids, number);
        std::cout << ",\"points\":";
        optional(action.points);
        std::cout << ",\"next\":" << action.nextDice << ",\"hot\":"
                  << (action.hotDice ? "true" : "false") << ",\"replacement\":";
        optional(action.replacement);
        std::cout << ",\"value\":" << action.value << ",\"bust\":";
        optional(action.bust);
        std::cout << '}';
    });
}

void run()
{
    const auto operation = read<std::string>();
    Rules rules;
    rules.target = read<Points>();
    rules.playerScore = read<Points>();
    rules.opponentScore = read<Points>();
    rules.badge = static_cast<Badge>(read<int>());
    rules.tier = read<int>();
    rules.specialScore = read<Points>();
    rules.mode = static_cast<Mode>(read<int>());
    rules.cancelled = read<int>() != 0;
    std::vector<Die> full;
    for (int i = 0; i < 6; ++i) {
        full.push_back(readDie());
    }
    const auto extra = readDie();
    Solver solver(full, extra, rules);
    if (operation == "sequence") {
        using Clock = std::chrono::steady_clock;
        const auto requests = count(1000);
        std::cout << '[';
        for (unsigned index = 0; index < requests; ++index) {
            const auto player = read<Points>();
            const auto opponent = read<Points>();
            const auto turn = read<Points>();
            const int charges = read<int>();
            const int depth = read<int>();
            std::vector<Face> roll;
            for (auto size = count(7); size; --size) {
                roll.push_back({read<int>(), read<int>()});
            }
            const auto start = Clock::now();
            solver.setRecordedScores(player, opponent);
            const auto result = solver.rank(roll, turn, charges, depth);
            const auto ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
            const auto stats = solver.statistics();
            if (index) {
                std::cout << ',';
            }
            std::cout << "{\"ms\":" << ms << ",\"work\":" << stats.work
                      << ",\"cache_hits\":" << stats.cacheHits << ",\"cache_entries\":"
                      << stats.cacheEntries << ",\"actions\":";
            actions(result);
            std::cout << '}';
        }
        std::cout << ']';
        return;
    }

    if (operation == "score") {
        std::vector<Points> result;
        for (auto cases = count(100'000); cases; --cases) {
            std::vector<int> faces;
            for (auto n = count(7); n; --n) {
                faces.push_back(read<int>());
            }
            result.push_back(solver.score(faces));
        }
        array(result, number);
        return;
    }
    if (operation == "outcomes" || operation == "bust") {
        std::vector<int> pool;
        for (auto n = count(7); n; --n) {
            pool.push_back(read<int>());
        }
        if (operation == "bust") {
            number(solver.bust(pool));
        } else {
            array(solver.outcomes(pool), [](const Outcome& outcome) {
                std::cout << '[' << outcome.probability << ',';
                array(outcome.faces, [](const auto& face) {
                    std::cout << '[';
                    array(face.first, number);
                    std::cout << ',' << face.second << ']';
                });
                std::cout << ']';
            });
        }
        return;
    }
    std::vector<Face> roll;
    for (auto n = count(7); n; --n) {
        roll.push_back({read<int>(), read<int>()});
    }
    if (operation == "holds") {
        array(solver.holds(roll), [](const Hold& hold) {
            std::cout << '[' << hold.score << ',';
            array(hold.ids, number);
            std::cout << ',';
            array(hold.remaining, [](const auto& weights) { array(weights, number); });
            std::cout << ']';
        });
        return;
    }
    const bool bounded = operation == "rank_bounded";
    if (operation != "rank" && !bounded) {
        throw std::invalid_argument("unknown command");
    }
    const auto turn = read<Points>();
    const int chargesInput = read<int>();
    const int depthInput = read<int>();
    const auto budget = read<std::uint64_t>();
    const auto repeat = count(1000);
    const auto cancellationMs = count(60'000);
    const auto cacheEntries = bounded ? read<std::size_t>() : 0;
    const auto cacheBytes = bounded ? read<std::size_t>() : 0;
    if (bounded && (!cacheEntries || !cacheBytes)) {
        throw std::invalid_argument("bounded rank requires both cache limits");
    }
    if (!repeat) {
        throw std::invalid_argument("at least one calculation is required");
    }
    const auto charges = chargesInput == -1 ? solver.maxCharges() : chargesInput;
    const auto depth = depthInput == -1 ? Solver::defaultDepth(charges) : depthInput;
    std::stop_source cancellation;
    std::mutex mutex;
    std::condition_variable_any wake;
    std::jthread timer;
    if (cancellationMs) {
        timer = std::jthread([&](std::stop_token stop) {
            std::unique_lock lock(mutex);
            wake.wait_for(lock, stop, std::chrono::milliseconds(cancellationMs), [] { return false; });
            if (!stop.stop_requested()) {
                stopRequestedAt.store(Clock::now().time_since_epoch().count());
                cancellation.request_stop();
            }
        });
    }
    using Clock = std::chrono::steady_clock;
    std::vector<Action> result;
    std::vector<std::pair<double, Statistics>> measurements;
    for (unsigned i = 0; i < repeat; ++i) {
        const auto start = Clock::now();
        try {
            result = solver.rank(roll, turn, charges, depth, {cancellation.get_token(), budget, cacheEntries, cacheBytes});
        } catch (const Interrupted& error) {
            if (const auto requestedAt = stopRequestedAt.load(); error.cancelled() && requestedAt) {
                const auto duration = Clock::now().time_since_epoch() - Clock::duration(requestedAt);
                stopReactionMs = std::chrono::duration<double, std::milli>(duration).count();
            }
            throw;
        }
        const auto elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start);
        measurements.emplace_back(elapsed.count(), solver.statistics());
    }
    std::cout << "{\"actions\":";
    actions(result);
    std::cout << ",\"measurements\":";
    array(measurements, [](const auto& measurement) {
        const auto& [ms, stats] = measurement;
        std::cout << "{\"ms\":" << ms << ",\"work\":" << stats.work
                  << ",\"cache_hits\":" << stats.cacheHits << ",\"cache_entries\":"
                  << stats.cacheEntries << ",\"estimated_cache_bytes\":" << stats.estimatedCacheBytes << '}';
    });
    std::cout << '}';
}
} // namespace

int main()
{
    std::cout << std::setprecision(17);
    try {
        run();
        std::cout << '\n';
    } catch (const Interrupted& error) {
        std::cout << "{\"interrupted\":\"" << (error.cancelled() ? "cancelled" : error.cacheLimit() ? "cache_limit" : "budget") << '"';
        if (stopReactionMs) {
            std::cout << ",\"reaction_ms\":" << *stopReactionMs;
        }

        std::cout << "}\n";

        return 2;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
