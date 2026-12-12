// SPDX-License-Identifier: GPL-3.0-only
#include "diagnostic.h"
#include "publication_check.h"

#include <latch>

#include <iostream>
#include <string>
#include <sstream>
#include <string_view>

using namespace kcd2::integration;
using namespace std::chrono_literals;
namespace solver = kcd2::solver;

namespace {

void require(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

MathState mixed()
{
    MathState state{.ready = true, .effects = Effects::none, .target = 1500,
                    .player = 0, .opponent = 0, .turn = 0};
    constexpr solver::Weights ordinary{0, 1, 1, 1, 1, 1, 1};
    constexpr int faces[]{6, 4, 4, 6, 1, 6};
    for (int i = 0; i < 6; ++i) {
        state.dice[i] = {i, ordinary, faces[i], DieState::available};
    }
    state.dice[0].weights = solver::Weights{0, 1, 5, 6, 2, 2, 2};
    state.dice[1].weights = solver::Weights{0, 2, 1, 1, 1, 1, 3};
    return state;
}

Result await(Worker& worker, Key key, Status status)
{
    auto result = worker.wait(key, 25s);
    require(result.key == key && result.status == status, "unexpected worker result");
    require(result.actions.empty() == (status != Status::ready), "partial or missing actions");
    return result;
}

void checkValidity()
{
    ValidityFence fence;
    const auto oldResult = *fence.capture();
    std::latch entered(1), resume(1);
    std::thread concurrentWriter([&] {
        const ValidityFence::Mutation mutation(fence);
        entered.count_down();
        resume.wait();
    });
    entered.wait();
    const bool invalidBeforeUpdate = !fence.current(oldResult) && !fence.capture();
    {
        const ValidityFence::Mutation nested(fence);
        fence.invalidate(); // Save load or observation loss during a transition.
    }
    const bool overlapStillActive = !fence.capture();
    resume.count_down();
    concurrentWriter.join();
    require(invalidBeforeUpdate && overlapStillActive, "in-flight writes admitted");
    const auto fresh = fence.capture();
    require(fresh && *fresh != oldResult && !fence.current(oldResult),
            "old result restored after an identical state");

    // Consume a published ticket after a mutation which started and finished
    // before the next Update.
    {
        const ValidityFence::Mutation one(fence);
        const ValidityFence::Mutation reentry(fence);
        require(!fence.current(*fresh), "published ticket survived reentry");
    }
    require(!fence.current(*fresh) && fence.capture(), "consumer accepted stale publication");
}

void checkHistoricalPublication()
{
    Timeline source(newProcessId());
    source.beginGame();
    source.beginTurn();
    source.beginRoll();
    const auto frozen = source.observe(mixed(), 1);
    ValidityFence fence;
    const PublicationObservation sent{frozen.key, *fence.capture(), 37, frozen.math};
    Result result;
    result.key = sent.key;
    result.status = Status::ready;
    require(confirmedAtUpdate(sent, result, sent, fence), "matching Update rejected");

    auto sample = sent;
    sample.math.ready = false;
    require(!confirmedAtUpdate(sent, result, sample, fence), "loss of ready missed");
    sample = sent;
    sample.math.dice[0].state = DieState::selected;
    require(!confirmedAtUpdate(sent, result, sample, fence), "updated selection missed");
    sample = sent;
    sample.modelToken = 38;
    require(!confirmedAtUpdate(sent, result, sample, fence), "new model accepted old result");
    sample = sent;
    sample.key = source.observe(mixed(), 3).key;
    require(confirmedAtUpdate(sent, result, sample, fence), "cursor invalidated reassessment");

    std::latch readyToCheck(1), loaderStarted(1), allowLoadEnd(1);
    std::thread loader([&] {
        readyToCheck.wait();
        const ValidityFence::Mutation mutation(fence);
        loaderStarted.count_down();
        allowLoadEnd.wait();
    });
    readyToCheck.count_down();
    loaderStarted.wait();
    const bool loadRejected = !confirmedAtUpdate(sent, result, sample, fence);
    allowLoadEnd.count_down();
    loader.join();
    require(loadRejected && !confirmedAtUpdate(sent, result, sample, fence), "old result restored after load");
    sample.ticket = *fence.capture();
    require(!confirmedAtUpdate(sent, result, sample, fence), "fresh ticket reused old result");

    source.invalidate();
    fence.invalidate();
    require(!fence.current(sample.ticket), "session end failed to invalidate");
}

void check()
{
    checkValidity();
    checkHistoricalPublication();
    const auto process = newProcessId();
    Timeline timeline(process);
    Worker worker(process, {.cacheLifetime = 2s});
    worker.submit(timeline.beginGame());
    worker.submit(timeline.beginTurn());
    worker.submit(timeline.beginRoll());
    auto state = mixed();
    const auto initial = timeline.observe(state, {});
    const auto mailboxDeadline = std::chrono::steady_clock::now() + 2s;
    while (!worker.trySubmit(initial)) {
        require(std::chrono::steady_clock::now() < mailboxDeadline, "trySubmit remained busy");
        std::this_thread::yield();
    }
    const auto first = await(worker, initial.key, Status::ready);
    auto polled = worker.tryLatest();
    while (!polled) {
        require(std::chrono::steady_clock::now() < mailboxDeadline, "tryLatest remained busy");
        std::this_thread::yield();
        polled = worker.tryLatest();
    }
    require(polled->key == initial.key && polled->status == Status::ready, "mailbox returned a different result");
    require(first.metric == solver::Mode::race && first.stats.cacheEntries > 0, "missing race calculation");
    const auto cursor = timeline.observe(state, 1);
    require(cursor.key == initial.key && cursor.cursorRevision > initial.cursorRevision, "cursor identity");
    worker.submit(cursor);
    require(worker.counters().queued == 1, "cursor queued a calculation");

    state.dice[1].state = DieState::selected;
    const auto selection = timeline.observe(state, 1);
    worker.submit(selection);
    state.dice[1].state = DieState::available;
    state.dice[0].state = DieState::selected;
    const auto newer = timeline.observe(state, 0);
    worker.submit(newer);
    worker.submit(selection);
    require(await(worker, newer.key, Status::ready).selected == std::vector<int>{0}, "obsolete selection");
    require(await(worker, selection.key, Status::cancelled).reason == Reason::superseded, "stale key accepted");

    worker.submit(timeline.beginRoll());
    const auto sameFaces = timeline.observe(state, {});
    require(sameFaces.key.roll != newer.key.roll && sameFaces.key.game == newer.key.game,
            "identical consecutive faces merged");
    worker.submit(sameFaces);
    const auto warm = await(worker, sameFaces.key, Status::ready);
    require(warm.stats.cacheHits > 0 && warm.stats.work < first.stats.work, "same game cache lost");
    state.dice[0].state = DieState::setAside;
    state.dice[0].face.reset();
    state.turn = 100;
    worker.submit(timeline.beginRoll());
    const auto partial = timeline.observe(state, {});
    const auto adapted = adapt(partial, solver::Mode::finish);
    require(adapted.request && adapted.request->full.size() == 6 &&
            adapted.request->roll.size() == 5 && adapted.request->selected.empty(), "partial pool mismatch");
    worker.submit(partial);
    await(worker, partial.key, Status::ready);

    // Only the confirmed boundary stream advances the turn, even when both
    // turns bust and the recorded scores and first roll are identical.
    const auto priorTurn = timeline.beginTurn();
    worker.submit(priorTurn);
    await(worker, priorTurn.key, Status::incomplete);
    const auto turn = timeline.beginTurn();
    worker.submit(turn);
    require(turn.key.turn == partial.key.turn + 2 && turn.key.roll == 0, "scoreless turn boundaries");
    worker.submit(timeline.beginRoll());
    state = mixed();
    const auto afterBusts = timeline.observe(state, {});
    require(afterBusts.key.roll == initial.key.roll && afterBusts.key != initial.key, "reset ordinal aliases");
    worker.submit(afterBusts);
    await(worker, afterBusts.key, Status::ready);

    // Re-entry or missing unaccounted transitions are not guessed from a
    // subsequent identical ready snapshot. Recovery requires fresh boundaries.
    const auto lost = timeline.loseContinuity();
    worker.submit(lost);
    const auto sameAfterGap = timeline.observe(state, {});
    worker.submit(sameAfterGap);
    worker.submit(afterBusts);
    await(worker, sameAfterGap.key, Status::incomplete);
    require(await(worker, afterBusts.key, Status::cancelled).reason == Reason::superseded, "gap resurrected old result");
    worker.submit(timeline.beginGame());
    worker.submit(timeline.beginTurn());
    worker.submit(timeline.beginRoll());
    const auto restored = timeline.observe(state, {});
    require(restored.key.game != afterBusts.key.game, "recovery reused session");
    worker.submit(restored);
    await(worker, restored.key, Status::ready);

    // All dice selected in a single scoring roll, then the original pool
    // returns after hot dice. The synthetic authority supplied a roll event.
    for (auto& die : state.dice) {
        die.state = DieState::selected;
        die.face = 1;
    }
    const auto beforeHot = timeline.observe(state, {});
    require(adapt(beforeHot, solver::Mode::race).request->selected.size() == 6, "hot dice selection");
    worker.submit(timeline.beginRoll());
    state = mixed();
    state.turn = 8000;
    const auto afterHot = timeline.observe(state, {});
    const auto nextPool = adapt(afterHot, solver::Mode::race);
    require(afterHot.key.roll == beforeHot.key.roll + 1 && nextPool.request->roll.size() == 6 &&
            nextPool.request->selected.empty() && nextPool.request->full[0].weights == *state.dice[0].weights,
            "hot dice did not recover original profiles");
    state = mixed();

    const auto ended = timeline.invalidate();
    worker.submit(ended);
    await(worker, ended.key, Status::incomplete);
    worker.submit(timeline.beginGame());
    worker.submit(timeline.beginTurn());
    worker.submit(timeline.beginRoll());
    state = mixed();
    state.effects = Effects::unknown;
    const auto unknown = timeline.observe(state, {});
    worker.submit(unknown);
    require(await(worker, unknown.key, Status::incomplete).reason == Reason::unknownEffects, "unknown effects");
    state.effects = Effects::unsupported;
    const auto unsupported = timeline.observe(state, {});
    worker.submit(unsupported);
    await(worker, unsupported.key, Status::unsupported);
    state.effects = Effects::resolvedHeadstart;
    state.player = 100;
    const auto headstart = timeline.observe(state, {});
    require(adapt(headstart, solver::Mode::race).request->rules.playerScore == 100, "Headstart duplicated");
    require(headstart.key.game > sameFaces.key.game, "game identity reused");
    worker.submit(headstart);
    const auto nextGame = await(worker, headstart.key, Status::ready);
    require(worker.counters().cacheResets >= 1 && nextGame.stats.work > warm.stats.work,
            "game boundary did not clear the cache");
    const auto load = timeline.invalidate();
    worker.submit(load);
    worker.submit(headstart);
    await(worker, load.key, Status::incomplete);

    Worker budgetWorker(process, {.workBudget = 10});
    budgetWorker.submit(initial);
    require(await(budgetWorker, initial.key, Status::cancelled).reason == Reason::workBudget, "budget status");
    Worker cacheWorker(process, {.cacheEntryLimit = 12});
    cacheWorker.submit(initial);
    const auto limited = await(cacheWorker, initial.key, Status::cancelled);
    require(limited.reason == Reason::cacheLimit && limited.stats.cacheEntries == 12, "cache capacity");

    auto jokerState = initial.math;
    (*jokerState.dice[0].weights)[0] = 1;
    const GameSnapshot joker{initial.key, jokerState, 0, {}};
    require(adapt(joker, solver::Mode::race).reason == Reason::unsupportedJoker, "joker accepted");

    Settings capped{.depth = 8, .estimatedCacheByteLimit = 1024 * 1024};
    Worker byteWorker(process, capped);
    byteWorker.submit(initial);
    const auto byteLimited = await(byteWorker, initial.key, Status::cancelled);
    require(byteLimited.reason == Reason::cacheLimit && byteLimited.stats.cacheEntries > 12 &&
            byteLimited.stats.estimatedCacheBytes <= capped.estimatedCacheByteLimit &&
            byteLimited.stats.estimatedCacheBytes >= capped.estimatedCacheByteLimit * 9 / 10,
            "in-flight byte budget did not stop the heavy calculation");

    Worker expiryWorker(process, {.depth = 1, .cacheLifetime = 10ms});
    expiryWorker.submit(initial);
    await(expiryWorker, initial.key, Status::ready);
    const auto ttlDeadline = std::chrono::steady_clock::now() + 2s;
    while (!expiryWorker.counters().cacheResets && std::chrono::steady_clock::now() < ttlDeadline) {
        std::this_thread::sleep_for(1ms);
    }
    require(expiryWorker.counters().cacheResets == 1, "idle cache expiry");

    Worker heavy(process, {.depth = 12});
    heavy.submit(initial);
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!heavy.counters().started && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::yield();
    }
    require(heavy.counters().started == 1, "heavy job never started");
    const auto requestedAt = std::chrono::steady_clock::now();
    heavy.submit(load);
    require(await(heavy, initial.key, Status::cancelled).reason == Reason::superseded, "in-flight invalidation");
    await(heavy, load.key, Status::incomplete);
    while (!heavy.counters().discarded && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::yield();
    }
    require(heavy.counters().discarded == 1, "cancelled active result reached publication");
    std::ostringstream diagnostics;
    writeDiagnostic(diagnostics, DiagnosticEvent::discarded, initial, {.depth = 12}, nullptr, heavy.counters());
    require(diagnostics.str().find("solver_result_discarded") != std::string::npos, "discard diagnostic");
    writeDiagnostic(diagnostics, terminalEvent(limited), initial, {}, &limited);
    require(diagnostics.str().find("solver_cancelled") != std::string::npos, "cancellation diagnostic");
    Result failed;
    failed.key = initial.key;
    failed.reason = Reason::failed;
    writeDiagnostic(diagnostics, terminalEvent(failed), initial, {}, &failed);
    require(diagnostics.str().find("solver_error") != std::string::npos, "error diagnostic");
    bool rejected = false;
    try {
        writeDiagnostic(diagnostics, DiagnosticEvent::result, sameFaces, {}, &first);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "stale diagnostic recommendation");

    const auto observedMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - requestedAt).count();
    auto stopping = std::make_unique<Worker>(process, Settings{.depth = 12});
    const auto cancelDeadline = std::chrono::steady_clock::now() + 2s;
    while (!stopping->trySubmit(initial)) {
        require(std::chrono::steady_clock::now() < cancelDeadline, "shutdown mailbox remained busy");
        std::this_thread::yield();
    }
    while (!stopping->tryCancel(initial.key)) {
        require(std::chrono::steady_clock::now() < cancelDeadline, "tryCancel remained busy");
        std::this_thread::yield();
    }
    require(await(*stopping, initial.key, Status::cancelled).reason == Reason::userCancelled,
            "mailbox failed to retire cancelled work");
    stopping = std::make_unique<Worker>(process, Settings{.depth = 12});
    stopping->submit(initial);
    const auto shutdownDeadline = std::chrono::steady_clock::now() + 5s;
    while (!stopping->counters().started && std::chrono::steady_clock::now() < shutdownDeadline) {
        std::this_thread::yield();
    }
    require(stopping->counters().started == 1, "shutdown job never started");
    const auto shutdownStart = std::chrono::steady_clock::now();
    stopping.reset(); // Join on the owner thread, outside any game callback or loader lock.
    const auto shutdownMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - shutdownStart).count();

    std::cout << "Integration lifecycle, validation, capacity, idle TTL and cancellation passed; "
              << "stop-to-discard observer latency " << observedMs << " ms; owner shutdown " << shutdownMs << " ms; byte-limited cache " << byteLimited.stats.estimatedCacheBytes << " bytes\n";
}

template<class T>
T read()
{
    T value{};
    require(static_cast<bool>(std::cin >> value), "invalid replay input");
    return value;
}

void replay(bool jsonl)
{
    const auto process = newProcessId();
    Timeline timeline(process);
    const Settings settings;
    Worker worker(process, settings);
    Key lastLogged;
    for (std::string command; std::cin >> command;) {
        if (command == "start") {
            worker.submit(timeline.beginGame());
            worker.submit(timeline.beginTurn());
        } else if (command == "roll") {
            worker.submit(timeline.beginRoll());
        } else if (command == "end" || command == "load") {
            worker.submit(timeline.invalidate());
        } else if (command == "state") {
            MathState s{};
            s.ready = read<int>() == 1;
            s.effects = static_cast<Effects>(read<int>());
            s.target = read<solver::Points>();
            s.player = read<solver::Points>();
            s.opponent = read<solver::Points>();
            s.turn = read<solver::Points>();
            const auto cursor = read<int>();
            for (auto& die : s.dice) {
                die.id = read<int>();
                die.state = static_cast<DieState>(read<int>());
                die.face = read<int>();
                auto& weights = die.weights.emplace();
                for (auto& weight : weights) {
                    weight = read<double>();
                }
            }
            const auto snapshot = timeline.observe(s, cursor < 0 ? std::nullopt : std::optional(cursor));
            const bool changed = lastLogged != snapshot.key;
            if (jsonl && changed && adapt(snapshot, settings.mode).request) {
                writeDiagnostic(std::cout, DiagnosticEvent::request, snapshot, settings);
            }
            worker.submit(snapshot);
            const auto result = worker.wait(snapshot.key, 25s);
            require(result.status != Status::calculating, "replay calculation timed out");
            if (jsonl) {
                if (changed) {
                    writeDiagnostic(std::cout, terminalEvent(result), snapshot, settings, &result, worker.counters());
                    lastLogged = snapshot.key;
                }
                continue;
            }
            std::cout << static_cast<int>(result.status) << ' ' << result.key.game << ' ' << result.key.roll
                      << ' ' << result.key.math << ' ' << snapshot.cursorRevision << ' '
                      << result.elapsedMs << ' ' << worker.counters().queued << ' '
                      << result.stats.cacheEntries << ' ' << result.stats.cacheHits << ' '
                      << result.stats.estimatedCacheBytes << '\n';
        } else {
            throw std::runtime_error("unknown replay command");
        }
    }
}

} // namespace

int main(int argc, char** argv)
{
    try {
        if (argc > 1) {
            replay(std::string_view(argv[1]) == "--jsonl");
        } else {
            check();
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
