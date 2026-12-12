// SPDX-License-Identifier: GPL-3.0-only
#include "advisor.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <random>
#include <utility>

namespace kcd2::integration {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

ProcessId newProcessId()
{
    std::random_device random;
    ProcessId id{};
    do {
        for (auto& word : id) {
            word = (std::uint64_t{random()} << 32) | random();
        }
    } while (id == ProcessId{});
    return id;
}

Timeline::Timeline(ProcessId process)
{
    if (process == ProcessId{}) {
        throw std::invalid_argument("missing process instance");
    }
    key.process = process;
}

GameSnapshot Timeline::snapshot() const { return {key, math, cursorRevision, highlighted}; }

GameSnapshot Timeline::invalidate()
{
    key.game = key.turn = key.roll = 0;
    ++key.math;
    math = {};
    highlighted.reset();
    ++cursorRevision;
    return snapshot();
}

GameSnapshot Timeline::beginGame()
{
    invalidate();
    key.game = ++games;
    return snapshot();
}

GameSnapshot Timeline::beginTurn()
{
    if (!key.game) {
        throw std::logic_error("turn without an active game");
    }
    ++key.turn;
    key.roll = 0;
    ++key.math;
    math = {};
    highlighted.reset();
    ++cursorRevision;
    return snapshot();
}

GameSnapshot Timeline::loseContinuity()
{
    return invalidate();
}

GameSnapshot Timeline::beginRoll()
{
    if (!key.game || !key.turn) {
        throw std::logic_error("roll without an active turn");
    }
    ++key.roll;
    ++key.math;
    math = {};
    highlighted.reset();
    ++cursorRevision;
    return snapshot();
}

GameSnapshot Timeline::observe(MathState state, std::optional<int> cursor)
{
    if (math != state) {
        math = std::move(state);
        ++key.math;
    }
    if (highlighted != cursor) {
        highlighted = cursor;
        ++cursorRevision;
    }
    return snapshot();
}

Adapted adapt(const GameSnapshot& snapshot, solver::Mode mode)
{
    using enum Reason;
    using enum Status;
    const auto& state = snapshot.math;
    if (!snapshot.key.game || !snapshot.key.turn || !snapshot.key.roll || !snapshot.key.math || !state.ready) {
        return {incomplete, noReadyRoll, {}};
    }
    if (state.effects == Effects::unknown) {
        return {incomplete, unknownEffects, {}};
    }
    if (state.effects != Effects::none && state.effects != Effects::resolvedHeadstart) {
        return {unsupported, unsupportedEffects, {}};
    }
    if (!state.target || !state.player || !state.opponent || !state.turn ||
        *state.target <= 0 || *state.target > 1'000'000'000 ||
        *state.player < 0 || *state.player >= *state.target ||
        *state.opponent < 0 || *state.opponent >= *state.target ||
        *state.turn < 0 || *state.turn > 1'000'000'000) {
        return {incomplete, invalidScore, {}};
    }

    if (state.unverifiedJoker) return {unsupported, unsupportedJoker, {}};

    SolverRequest request{};
    request.key = snapshot.key;
    // Headstart is included in the observed recorded score.
    request.rules = {.target = *state.target, .playerScore = *state.player,
                     .opponentScore = *state.opponent, .mode = mode};
    request.turn = *state.turn;
    for (std::size_t i = 0; i < state.dice.size(); ++i) {
        const auto& die = state.dice[i];
        const auto prior = std::span(request.full).first(i);
        if (die.id < 0 || !die.weights || !die.state || std::ranges::any_of(prior, [&](const auto& entry) {
                return entry.id == die.id;
            })) {
            return {incomplete, invalidDice, {}};
        }
        const auto& weights = *die.weights;
        const double total = std::accumulate(weights.begin(), weights.end(), 0.0);
        if (total <= 0 || !std::isfinite(total) || std::ranges::any_of(weights, [](double weight) {
                return weight < 0 || !std::isfinite(weight);
            })) {
            return {incomplete, invalidDice, {}};
        }
        if (weights.front() > 0) {
            return {unsupported, unsupportedJoker, {}};
        }
        request.full[i] = {die.id, weights};
        switch (*die.state) {
        case DieState::setAside:
            continue;
        case DieState::selected:
            request.selected.push_back(die.id);
            break;
        case DieState::available:
            break;
        default:
            return {incomplete, invalidDice, {}};
        }
        if (!die.face || *die.face < 0 || *die.face > 6 || weights[*die.face] <= 0) {
            return {incomplete, invalidDice, {}};
        }
        request.roll.push_back({die.id, *die.face});
    }
    if (request.roll.empty()) {
        return {incomplete, invalidDice, {}};
    }
    return {calculating, none, std::move(request)};
}

Worker::Worker(ProcessId process, Settings settings) : process(process), settings(settings)
{
    if (process == ProcessId{} || settings.depth < 0 || settings.depth > 30 ||
        !settings.cacheEntryLimit || !settings.estimatedCacheByteLimit || settings.cacheLifetime <= 0ms ||
        (settings.mode != solver::Mode::race && settings.mode != solver::Mode::finish)) {
        throw std::invalid_argument("invalid worker settings");
    }
    thread = std::jthread([this](std::stop_token shutdown) { run(shutdown); });
}

Worker::~Worker()
{
    {
        std::scoped_lock lock(mutex);
        thread.request_stop();
        active.request_stop();
    }
    wake.notify_all();
    thread.join();
}

void Worker::submit(GameSnapshot snapshot)
{
    std::scoped_lock lock(mutex);
    submitLocked(std::move(snapshot));
}

bool Worker::trySubmit(GameSnapshot snapshot)
{
    const std::unique_lock lock(mutex, std::try_to_lock);
    if (!lock) {
        return false;
    }
    submitLocked(std::move(snapshot));
    return true;
}

void Worker::submitLocked(GameSnapshot snapshot)
{
    const auto& key = snapshot.key;
    if (key.process != process || key.math <= result.key.math) {
        return;
    }
    if (active.request_stop()) {
        stopRequested = Clock::now();
    }
    counts.replaced += pending.has_value();
    auto input = adapt(snapshot, settings.mode);
    pending = std::move(input.request);
    counts.queued += pending.has_value();
    result = {};
    result.key = key;
    result.metric = settings.mode;
    result.status = input.status;
    result.reason = input.reason;
    wake.notify_all();
}

void Worker::cancel(const Key& key)
{
    std::scoped_lock lock(mutex);
    cancelLocked(key);
}

bool Worker::tryCancel(const Key& key)
{
    const std::unique_lock lock(mutex, std::try_to_lock);
    if (!lock) {
        return false;
    }
    cancelLocked(key);
    return true;
}

void Worker::cancelLocked(const Key& key)
{
    if (result.key == key && result.status == Status::calculating) {
        if (active.request_stop()) {
            stopRequested = Clock::now();
        }
        pending.reset();
        result.status = Status::cancelled;
        result.reason = Reason::userCancelled;
        wake.notify_all();
    }
}

Result Worker::latest() const
{
    std::scoped_lock lock(mutex);
    return result;
}

std::optional<Result> Worker::tryLatest() const
{
    const std::unique_lock lock(mutex, std::try_to_lock);
    if (!lock) {
        return std::nullopt;
    }
    return result;
}

Counters Worker::counters() const
{
    std::scoped_lock lock(mutex);
    return counts;
}

Result Worker::wait(const Key& key, std::chrono::milliseconds timeout)
{
    std::unique_lock lock(mutex);
    wake.wait_for(lock, timeout, [&] {
        return result.key != key || result.status != Status::calculating;
    });
    if (result.key == key) {
        return result;
    }
    Result superseded;
    superseded.key = key;
    superseded.status = Status::cancelled;
    superseded.reason = Reason::superseded;
    superseded.metric = settings.mode;
    return superseded;
}

void Worker::run(std::stop_token shutdown)
{
    std::optional<solver::Solver> cache;
    std::array<solver::Die, 6> cachedDice{};
    std::uint64_t cachedGame = 0;
    solver::Points cachedTarget = 0;
    Clock::time_point expires{};
    std::unique_lock lock(mutex);
    while (!shutdown.stop_requested()) {
        if (cache && (Clock::now() >= expires || result.key.game != cachedGame)) {
            lock.unlock();
            cache.reset();
            lock.lock();
            ++counts.cacheResets;
        }
        if (!pending) {
            const auto deadline = cache ? expires : Clock::time_point::max();
            wake.wait_until(lock, shutdown, deadline, [&] {
                return pending.has_value() || (cache && result.key.game != cachedGame);
            });
            continue;
        }

        const auto request = std::move(*pending);
        pending.reset();
        const auto start = Clock::now();
        ++counts.started;
        active = std::stop_source{};
        stopRequested.reset();
        const auto stop = active.get_token();
        lock.unlock();
        Result computed{};
        computed.key = request.key;
        computed.metric = request.rules.mode;
        computed.selected = request.selected;
        bool cleared = false;
        try {
            if (!cache || cachedDice != request.full || cachedTarget != request.rules.target) {
                cleared = cache.has_value();
                cache.reset();
                // Inactive extra slot. No request in this adapter can roll it.
                const solver::Die extra{-1, {0, 1, 1, 1, 1, 1, 1}};
                cache.emplace(std::vector(request.full.begin(), request.full.end()), extra, request.rules);
                cachedDice = request.full;
                cachedTarget = request.rules.target;
                cachedGame = request.key.game;
                expires = start + settings.cacheLifetime;
            } else {
                cache->setRecordedScores(request.rules.playerScore, request.rules.opponentScore);
            }
            computed.actions = cache->rank(request.roll, request.turn, 0, settings.depth,
                                           {stop, settings.workBudget, settings.cacheEntryLimit,
                                            settings.estimatedCacheByteLimit});
            computed.status = Status::ready;
            computed.reason = Reason::none;
            computed.stats = cache->statistics();
        } catch (const solver::Interrupted& error) {
            computed.status = Status::cancelled;
            computed.reason = error.cancelled() ? Reason::superseded :
                error.cacheLimit() ? Reason::cacheLimit : Reason::workBudget;
            computed.stats = cache->statistics();
            if (error.cacheLimit()) {
                cache.reset();
                cleared = true;
            }
        } catch (const std::exception&) {
            computed.reason = Reason::failed;
            cleared = cache.has_value();
            cache.reset();
        }
        computed.elapsedMs = std::chrono::duration<double, std::milli>(Clock::now() - start).count();

        lock.lock();
        counts.cacheResets += cleared;
        if (result.key == request.key && result.status == Status::calculating && !stop.stop_requested()) {
            result = std::move(computed);
        } else {
            ++counts.discarded;
            if (stopRequested) {
                counts.lastStopToDiscardMs =
                    std::chrono::duration<double, std::milli>(Clock::now() - *stopRequested).count();
            }
        }
        wake.notify_all();
    }
}

} // namespace kcd2::integration
