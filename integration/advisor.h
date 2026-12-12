// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "solver.h"

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace kcd2::integration {

using ProcessId = std::array<std::uint64_t, 2>;
ProcessId newProcessId();

struct Key {
    ProcessId process{};
    std::uint64_t game = 0;
    std::uint64_t turn = 0;
    std::uint64_t roll = 0;
    std::uint64_t math = 0;
    bool operator==(const Key&) const = default;
};

enum class DieState { available, selected, setAside };
struct GameDie {
    int id = 0;
    std::optional<solver::Weights> weights;
    std::optional<int> face;
    std::optional<DieState> state;
    bool operator==(const GameDie&) const = default;
};
enum class Effects { unknown, none, resolvedHeadstart, unsupported };
struct MathState {
    bool ready = false; // Confirmed ready and local player's turn.
    Effects effects = Effects::unknown;
    std::optional<solver::Points> target, player, opponent, turn;
    std::array<GameDie, 6> dice{};
    bool unverifiedJoker = false;
    bool operator==(const MathState&) const = default;
};
struct GameSnapshot {
    const Key key;
    const MathState math;
    const std::uint64_t cursorRevision;
    const std::optional<int> highlighted;
};

// The ordered producer passes explicit confirmed lifecycle transitions.
class Timeline {
public:
    explicit Timeline(ProcessId process);
    GameSnapshot beginGame();
    GameSnapshot beginTurn();
    GameSnapshot beginRoll();
    GameSnapshot loseContinuity(); // Requires a new independently verified baseline.
    GameSnapshot invalidate(); // End of game or load. No game/roll is active afterwards.
    GameSnapshot observe(MathState state, std::optional<int> highlighted);

private:
    GameSnapshot snapshot() const;
    Key key;
    std::uint64_t games = 0;
    MathState math;
    std::uint64_t cursorRevision = 0;
    std::optional<int> highlighted;
};

enum class Status { incomplete, unsupported, calculating, cancelled, ready };
enum class Reason { none, noReadyRoll, unknownEffects, unsupportedEffects, invalidDice, invalidScore,
                    unsupportedJoker, superseded, userCancelled, workBudget, cacheLimit, failed };

struct Settings {
    int depth = 3;
    std::uint64_t workBudget = 0;
    std::size_t cacheEntryLimit = 450'000;
    std::size_t estimatedCacheByteLimit = 48 * 1024 * 1024;
    std::chrono::milliseconds cacheLifetime{30'000};
    solver::Mode mode = solver::Mode::race;
};
struct SolverRequest {
    Key key;
    std::array<solver::Die, 6> full;
    std::vector<solver::Face> roll;
    std::vector<int> selected;
    solver::Rules rules;
    solver::Points turn;
};
struct Adapted {
    Status status;
    Reason reason;
    std::optional<SolverRequest> request;
};
Adapted adapt(const GameSnapshot& snapshot, solver::Mode mode);

struct Result {
    Key key;
    Status status = Status::incomplete;
    Reason reason = Reason::noReadyRoll;
    solver::Mode metric = solver::Mode::race;
    std::vector<int> selected;
    std::vector<solver::Action> actions;
    solver::Statistics stats;
    double elapsedMs = 0;
};
struct Counters {
    std::uint64_t queued = 0;
    std::uint64_t started = 0;
    std::uint64_t replaced = 0;
    std::uint64_t discarded = 0;
    std::uint64_t cacheResets = 0;
    std::optional<double> lastStopToDiscardMs;
};

// One active calculation and at most one waiting request. Publication is a by-value poll.
class Worker {
public:
    Worker(ProcessId process, Settings settings = {});
    ~Worker();
    void submit(GameSnapshot snapshot);
    void cancel(const Key& key);
    Result latest() const;
    // Busy means retry on a subsequent observation. These calls never wait
    // for the worker mutex or for a calculation to finish.
    bool trySubmit(GameSnapshot snapshot);
    bool tryCancel(const Key& key);
    std::optional<Result> tryLatest() const;
    Counters counters() const;
    Result wait(const Key& key, std::chrono::milliseconds timeout);

private:
    void submitLocked(GameSnapshot snapshot);
    void cancelLocked(const Key& key);
    void run(std::stop_token shutdown);
    const ProcessId process;
    const Settings settings;
    mutable std::mutex mutex;
    std::condition_variable_any wake;
    Result result;
    std::optional<SolverRequest> pending;
    std::stop_source active;
    std::optional<std::chrono::steady_clock::time_point> stopRequested;
    Counters counts;
    std::jthread thread;
};

} // namespace kcd2::integration
