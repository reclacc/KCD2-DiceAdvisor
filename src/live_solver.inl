// SPDX-License-Identifier: GPL-3.0-only
// Included in the observer namespace. Only the owner sees the worker.
#ifdef DICE_ADVISOR_V12
void reportUiSkip(const char* reason) noexcept;
#endif
struct Owner {
    ai::ProcessId process = ai::newProcessId();
    ai::Settings settings{.depth =
#ifdef DICE_ADVISOR_V13
        advisorOptions.depth,
#else
        3,
#endif
 .workBudget = 10'000'000};
    ai::Worker worker{process, settings};
    ai::Key key{};
    ai::MathState math{};
#ifdef DICE_ADVISOR_V15
    std::array<dice::diagnostic::Badge, 2> observedBadges{};
    uint64_t observedSession{}, cacheGeneration{};
#endif
    uint64_t epoch{}, generation{}, stamp{}, revision{}, token{}, sequence{};
    bool done{};
    unsigned logged{};
#ifdef DICE_ADVISOR_V11
    std::array<char, 640> text{};
#ifdef DICE_ADVISOR_V13
    std::optional<int> cursorId;
#ifdef DICE_ADVISOR_V14
    std::array<int, 6> recommendedIds{};
    size_t recommendedCount{};
#endif
#endif
    uint64_t uiTicket{}, uiStamp{};
    bool uiFresh{};
#endif
    void cancel() {
#ifdef DICE_ADVISOR_V11
        uiFresh = false;
#endif
        if (key.math && !done) worker.tryCancel(key);
        key = {};
    }
};

SRWLOCK ownerLock = SRWLOCK_INIT;
Owner* owner{};
std::atomic<uint64_t> invalidations{};
using Shutdown = void(*)(void*);
std::atomic<Shutdown> originalShutdown{};

struct OwnerLease {
    bool acquired = TryAcquireSRWLockExclusive(&ownerLock) != 0;
    ~OwnerLease() { if (acquired) ReleaseSRWLockExclusive(&ownerLock); }
};

void invalidateSolver() noexcept
{
    ++invalidations;
    OwnerLease lease;
    if (lease.acquired && owner) owner->cancel();
}

void shutdownHook(void* self)
{
#ifdef DICE_ADVISOR_V13
    recordProbe("solver_shutdown_entered");
#endif
    enabled.store(false);
    inventoryFence.invalidate();
    AcquireSRWLockExclusive(&ownerLock);
    auto* retiring = owner;
    owner = nullptr;
    ReleaseSRWLockExclusive(&ownerLock);
    delete retiring;
    recordProbe("solver_stopped");
    originalShutdown.load()(self);
}

bool startSolver() noexcept
{
#ifdef DICE_ADVISOR_V13
    if (!advisorOptions.enabled) return false;
#endif
    try {
        auto candidate = std::make_unique<Owner>();
        AcquireSRWLockExclusive(&ownerLock);
        auto* slot = reinterpret_cast<void* volatile*>(startupTable + 24);
        auto* expected = reinterpret_cast<void*>(layout.base + 0x39E4058);
        originalShutdown.store(reinterpret_cast<Shutdown>(expected));
        DWORD protection{}, ignored{};
        bool installed = false;
        if (VirtualProtect(const_cast<void**>(slot), sizeof(void*), PAGE_READWRITE, &protection)) {
            installed = InterlockedCompareExchangePointer(slot, reinterpret_cast<void*>(&shutdownHook), expected) == expected;
            if (!VirtualProtect(const_cast<void**>(slot), sizeof(void*), protection, &ignored)) {
                if (installed) InterlockedCompareExchangePointer(slot, expected, reinterpret_cast<void*>(&shutdownHook));
                VirtualProtect(const_cast<void**>(slot), sizeof(void*), protection, &ignored);
                installed = false;
            }
        }
        if (installed) owner = candidate.release();
        ReleaseSRWLockExclusive(&ownerLock);
        return installed;
    } catch (...) {
        return false;
    }
}

#ifdef DICE_ADVISOR_V14
#ifdef DICE_ADVISOR_V15
bool ignoreOpponentBadge(const dice::diagnostic::Badge& badge)
{
    // Tin Doppelganger doubles its holder's last throw. Only the opponent's
    // future scoring is omitted from the race model.
    return badge.equipped == true && badge.type == 0 && badge.subtype == 5;
}
#endif

#ifdef DICE_ADVISOR_V16
bool inactiveHeadstartAgainstDefence(const std::array<dice::diagnostic::Badge, 2>& badges)
{
    const auto& player = badges[0];
    const auto& opponent = badges[1];
    // Confirmed buy-in matchup: cancellation clears the Headstart operand.
    // Defence can only cancel that equipped badge and cannot alter scoring
    // while its sole target is inactive. The ready frame supplies the scores.
    return player.equipped == true && player.type == 0 && player.subtype == 0 &&
           player.rawCounter == 0 && opponent.equipped == true &&
           opponent.type == 0 && opponent.subtype == 2 && opponent.rawCounter == 1;
}
#endif

ai::Effects observedEffects(const std::array<dice::diagnostic::Badge, 2>& badges)
{
#ifdef DICE_ADVISOR_V16
    if (inactiveHeadstartAgainstDefence(badges)) return ai::Effects::none;
#endif
    bool headstart = false;
    for (const auto& badge : badges) {
#ifdef DICE_ADVISOR_V15
        if (&badge == &badges[1] && ignoreOpponentBadge(badge)) continue;
#endif
        if (badge.equipped == false && badge.emptyItemHandle) continue;
        if (badge.equipped == true && badge.type == 0 && badge.subtype == 0) {
            headstart = true;
            continue;
        }
        return badge.equipped == true ? ai::Effects::unsupported : ai::Effects::unknown;
    }
    return headstart ? ai::Effects::resolvedHeadstart : ai::Effects::none;
}

constexpr const char* cursorInstruction(bool recommended, bool selected)
{
    if (recommended) return selected ? "KEEP SELECTED" : "SELECT";
    return selected ? "DESELECT" : "SKIP";
}
#endif

template<class Verify>
bool adviseCopy(const std::array<dice::diagnostic::Badge, 2>& badges, Verify verify, const Snapshot& s, const dice::ObservationGate::Call& call,
            uint64_t ticket)
{
    const auto epoch = invalidations.load();
    if (!s.transitions || s.count != 6 || !s.transitions->modelToken ||
        s.transitions->modelToken != s.transitions->lastDispatchToken) return false;

#ifdef DICE_ADVISOR_V14
    ai::MathState math{true, observedEffects(badges), s.target, s.score[0], s.score[1], s.turn[0]};
    math.unverifiedJoker = std::any_of(s.dice.begin(), s.dice.begin() + s.count,
        [](const Die& die) { return die.jokerSide || die.face == 0; });
#else
    for (const auto& badge : badges) {
        if (badge.equipped != false || !badge.emptyItemHandle) return false;
    }
    ai::MathState math{true, ai::Effects::none, s.target, s.score[0], s.score[1], s.turn[0]};
#endif
    for (unsigned i = 0; i < s.count; ++i) {
        const auto& d = s.dice[i];
#ifdef DICE_ADVISOR_V14
        if (!d.weights || d.jokerSide || d.face < 1 || d.face > 6 || d.state > 2) continue;
#else
        if (!d.weights || d.jokerSide || d.face < 1 || d.face > 6 || d.state > 2) return false;
#endif
        auto& dest = math.dice[i];
        dest.id = d.id;
        dest.face = d.face;
        dest.state = static_cast<ai::DieState>(d.state);
        auto& weights = dest.weights.emplace();
        std::copy(d.weights->begin(), d.weights->end(), weights.begin() + 1);
    }
    OwnerLease lease;
    if (!lease.acquired || !owner) return false;
    auto& o = *owner;
    auto current = [&] {
        return call.current() && enabled.load() && epoch == invalidations.load() &&
               inventoryFence.current(ticket) && dispatchStamp.load() == s.transitions->stamp;
    };
    if (!current()) return false;
#ifdef DICE_ADVISOR_V15
    const bool sameContext = o.observedSession == session && o.observedBadges == badges;
#else
    const bool sameContext = o.key.game == session;
#endif
    const bool same = o.key.math && sameContext && o.revision == baseRevision &&
        o.epoch == epoch && o.generation == call.resetGeneration() && o.token == s.transitions->modelToken &&
        o.stamp == s.transitions->stamp && o.math == math;
    std::optional<ai::Result> result;
    if (same) {
        if (o.done) {
#ifdef DICE_ADVISOR_V11
            const auto updateStamp = observationGate.callbackStamp();
            o.uiFresh = o.text[0] && verify() && current();
            o.uiTicket = ticket;
            o.uiStamp = updateStamp - 1;
#endif
            return true;
        }
        result = o.worker.tryLatest();
        if (!result || result->status == ai::Status::calculating) return true;
        if (result->key != o.key) {
#ifdef DICE_ADVISOR_V12
            reportUiSkip("result_key_mismatch");
#endif
            return false;
        }
    }
    if (!verify() || !current()) return false;
    if (!same) {
        o.cancel();
        // Internal nonzero observation namespaces, no native turn/roll claim.
#ifdef DICE_ADVISOR_V15
        const auto cacheGeneration = o.cacheGeneration + !sameContext;
#else
        const auto cacheGeneration = session;
#endif
        ai::Key key{o.process, cacheGeneration, session, baseRevision, ++o.sequence};
        if (!o.worker.trySubmit({key, math, 0, {}})) return false;
        o.key = key;
#ifdef DICE_ADVISOR_V15
        o.observedSession = session;
        o.observedBadges = badges;
        o.cacheGeneration = cacheGeneration;
#endif
        o.math = math;
        o.epoch = epoch;
        o.generation = call.resetGeneration();
        o.token = s.transitions->modelToken;
        o.revision = baseRevision;
        o.stamp = s.transitions->stamp;
        o.done = false;
#ifdef DICE_ADVISOR_V11
        o.text[0] = 0;
#ifdef DICE_ADVISOR_V14
        o.recommendedCount = 0;
#endif
#endif
        return current();
    }
    o.done = true;
#ifndef DICE_ADVISOR_V11
    if (o.logged >= 512) return true;
#endif
    LARGE_INTEGER verified{};
    QueryPerformanceCounter(&verified);
    if (!current()) return false;
    std::ostringstream fields;
    fields << ",\"scope\":\"historical_verified_snapshot\",\"currently_applicable\":null"
           << ",\"session\":" << session << ",\"generation\":" << o.generation
           << ",\"base_revision\":" << o.revision << ",\"math_revision\":" << o.key.math
           << ",\"verified_qpc\":" << verified.QuadPart << ",\"model_token\":\"" << std::hex
           << o.token << std::dec << "\",\"depth\":" << o.settings.depth << ",\"metric\":\"race_utility\",\"elapsed_ms\":" << result->elapsedMs
           << ",\"native_action_available\":null,\"cache_entries\":" << result->stats.cacheEntries;
    const bool ready = result->status == ai::Status::ready && !result->actions.empty();
    if (ready) {
        const auto& a = result->actions.front();
#ifdef DICE_ADVISOR_V15
        const bool approximate = ignoreOpponentBadge(badges[1]);
        fields << ",\"approximate\":" << (approximate ? "true" : "false");
#ifdef DICE_ADVISOR_V16
        if (inactiveHeadstartAgainstDefence(badges))
            fields << ",\"badge_interaction\":\"tin_headstart_inactive_against_tin_defence\"";
#endif
        if (approximate) {
            fields << ",\"ignored_opponent_badge\":{\"type\":0,\"subtype\":5,\"name\":\"tin_doppelganger\"}";
        }
#endif
        using kcd2::solver::ActionKind;
        if (a.kind != ActionKind::roll && a.kind != ActionKind::bank) return true;
        if (!a.points) return false;
#ifdef DICE_ADVISOR_V11
#ifdef DICE_ADVISOR_V14
        o.recommendedCount = std::min(a.ids.size(), o.recommendedIds.size());
        std::copy_n(a.ids.begin(), o.recommendedCount, o.recommendedIds.begin());
#endif
        std::ostringstream hint;
        hint.imbue(std::locale::classic());
#ifdef DICE_ADVISOR_V15
        if (approximate) hint << "Approximate advice: opponent badge ignored\n";
#endif
#ifdef DICE_ADVISOR_V13
        const bool ru = advisorOptions.russian;
        hint << (ru ? "РљРѕСЃС‚Рё (" : "Dice (") << a.ids.size() << "):";
        for (auto id : a.ids) {
            for (const auto& die : math.dice) {
                if (die.id == id) hint << " " << *die.face << " [#" << id << "]";
            }
        }
        hint << '\n' << (ru ? "РљРѕРјР±РёРЅР°С†РёСЏ +" : "Combination +") << *a.points - s.turn[0]
             << (ru ? "  |  РЎС‡С‘С‚ РїСЂРё Р·Р°РїРёСЃРё: " : "  |  Score if banked: ")
             << static_cast<int64_t>(s.score[0]) + *a.points << '\n';
        if (a.kind == ActionKind::roll) {
            hint << (ru ? "Р—Р°РїРёСЃР°С‚СЊ Рё РїСЂРѕРґРѕР»Р¶РёС‚СЊ" : "Score and continue");
            if (a.bust) hint << (ru ? "  |  Р РёСЃРє: " : "  |  Bust risk: ")
                             << std::fixed << std::setprecision(1) << *a.bust * 100 << "%";
        } else {
            hint << (ru ? "Р—Р°РїРёСЃР°С‚СЊ Рё РїРµСЂРµРґР°С‚СЊ С…РѕРґ" : "Score and pass");
        }
        if (advisorOptions.technical)
            hint << '\n' << (ru ? "Р“Р»СѓР±РёРЅР° " : "Depth ") << o.settings.depth
                 << "  |  " << std::fixed << std::setprecision(2) << result->elapsedMs << " ms";
#else
        hint << "Dice (" << a.ids.size() << "):";
        for (auto id : a.ids) {
            for (const auto& die : math.dice) {
                if (die.id == id) hint << " " << *die.face;
            }
        }
        hint << "  |  Combo +" << *a.points - s.turn[0] << "  |  Accumulated " << s.turn[0]
             << "  |  " << (a.kind == ActionKind::roll ? "Score and continue" : "Score and pass");
        if (a.kind == ActionKind::roll && a.bust) hint << "  |  Bust " << *a.bust * 100 << "%";
        hint << "  |  " << result->elapsedMs << " ms";
#endif
        const auto line = hint.str();
        if (line.size() < o.text.size()) {
            std::memcpy(o.text.data(), line.c_str(), line.size() + 1);
            o.uiTicket = ticket;
            o.uiStamp = observationGate.callbackStamp() - 1;
            o.uiFresh = current();
        }
#endif
        fields << ",\"action\":\"" << (a.kind == ActionKind::roll ? "roll" : "bank")
               << "\",\"combination_points\":" << *a.points - s.turn[0]
               << ",\"evaluation\":" << a.value << ",\"bust_probability\":";
        if (a.kind == ActionKind::roll && a.bust) fields << *a.bust;
        else fields << "null";
        fields << ",\"dice\":[";
        bool comma = false;
        for (auto id : a.ids) {
            for (const auto& die : math.dice) {
                if (die.id != id) continue;
                if (comma) fields << ',';
                fields << "{\"id\":" << id << ",\"face\":" << *die.face << '}';
                comma = true;
            }
        }
        fields << ']';
    } else {
        fields << ",\"reason_code\":" << static_cast<int>(result->reason);
#ifdef DICE_ADVISOR_V14
        const char* message = "Advice unavailable for this position";
        using enum ai::Reason;
        switch (result->reason) {
        case unknownEffects: message = "Advice unavailable: badge state unknown"; break;
        case unsupportedEffects: message = "Advice unavailable: unsupported badge"; break;
        case unsupportedJoker: message = "Advice unavailable: joker weights unverified"; break;
        case invalidDice: message = "Advice unavailable: dice data incomplete"; break;
        case cacheLimit:
        case workBudget: message = "Advice unavailable: calculation limit reached"; break;
        default: break;
        }
        strcpy_s(o.text.data(), o.text.size(), message);
        o.uiTicket = ticket;
        o.uiStamp = observationGate.callbackStamp() - 1;
        o.uiFresh = current();
#endif
    }
    if (o.logged < 512) {
        ++o.logged;
        recordProbe(ready ? "solver_result" : "solver_incomplete", fields.str().c_str());
    }
    return true;
}

bool advise(Address self, Address model, const Snapshot& s, const dice::ObservationGate::Call& call,
            uint64_t ticket)
{
    const auto sample = sampleDiagnostics(self, model, s);
    const auto& badges = sample.badges;
#ifdef DICE_ADVISOR_V14
    std::optional<int> cursor;
#endif
    auto verify = [&] {
        Snapshot check{};
        Address identity{};
        if (captureChecked(self, check, &identity) != ReadResult::valid || identity != model || check != s)
            return false;
        const auto verified = sampleDiagnostics(self, model, check);
#ifdef DICE_ADVISOR_V14
        if (verified.cursor == sample.cursor) cursor = verified.cursor.id;
#endif
        return verified.badges == badges;
    };
    const bool accepted = adviseCopy(badges, verify, s, call, ticket);
#ifdef DICE_ADVISOR_V13
    OwnerLease lease;
#ifdef DICE_ADVISOR_V14
    if (lease.acquired && owner) owner->cursorId = cursor;
#else
    if (lease.acquired && owner) owner->cursorId = sample.cursor.id;
#endif
#endif
    return accepted;
}

#ifdef DICE_ADVISOR_TRANSITIONS_TEST
bool testAdvice()
{
#ifdef DICE_ADVISOR_V14
    static_assert(std::string_view(cursorInstruction(true, false)) == "SELECT");
    static_assert(std::string_view(cursorInstruction(true, true)) == "KEEP SELECTED");
    static_assert(std::string_view(cursorInstruction(false, true)) == "DESELECT");
    static_assert(std::string_view(cursorInstruction(false, false)) == "SKIP");
    std::array<dice::diagnostic::Badge, 2> badgeProbe{};
    if (observedEffects(badgeProbe) != ai::Effects::unknown) return false;
    badgeProbe[0].equipped = true;
    badgeProbe[0].type = 0;
    badgeProbe[0].subtype = 0;
    badgeProbe[1].equipped = false;
    badgeProbe[1].emptyItemHandle = true;
    if (observedEffects(badgeProbe) != ai::Effects::resolvedHeadstart) return false;
    badgeProbe[0].subtype = 2;
    if (observedEffects(badgeProbe) != ai::Effects::unsupported) return false;
#ifdef DICE_ADVISOR_V15
    badgeProbe[0].subtype = 0;
    badgeProbe[1].equipped = true;
    badgeProbe[1].type = 0;
    badgeProbe[1].subtype = 5;
    if (observedEffects(badgeProbe) != ai::Effects::resolvedHeadstart) return false;
    badgeProbe[1].subtype = 2;
    if (observedEffects(badgeProbe) != ai::Effects::unsupported) return false;
    badgeProbe[1].equipped.reset();
    if (observedEffects(badgeProbe) != ai::Effects::unknown) return false;
    badgeProbe[0].subtype = 5;
    if (observedEffects(badgeProbe) != ai::Effects::unsupported) return false;
#endif
    ai::MathState joker{};
    joker.ready = true;
    joker.effects = ai::Effects::none;
    joker.target = 1500;
    joker.player = joker.opponent = joker.turn = 0;
    joker.unverifiedJoker = true;
    if (ai::adapt({{{1, 2}, 1, 1, 1, 1}, joker, 0, {}}, ai::Settings{}.mode).reason
        != ai::Reason::unsupportedJoker) return false;
#endif
    auto testOwner = std::make_unique<Owner>();
    owner = testOwner.get();
    session = baseRevision = 1;
    enabled.store(true);
    Snapshot s{};
    s.count = 6;
    s.target = 1500;
    s.transitions = TransitionSample{dispatchStamp.load(), 0, 42, 42};
    const int faces[]{6,1,3,6,2,5};
    for (int i = 0; i < 6; ++i) {
        s.dice[i].id = i;
        s.dice[i].face = faces[i];
        s.dice[i].weights.emplace().fill(1);
    }
    s.dice[0].weights = std::array<float,6>{1,5,6,2,2,2};
    s.dice[1].weights = std::array<float,6>{2,1,1,1,1,3};
    std::array<dice::diagnostic::Badge,2> badges{};
    for (auto& badge : badges) {
        badge.equipped = false;
        badge.emptyItemHandle = true;
    }
    dice::ObservationGate::Call call(observationGate);
    auto tick = [&](bool consistent) {
        return adviseCopy(badges, [=]{return consistent;}, s, call, *inventoryFence.capture());
    };
    const auto deadline = GetTickCount64() + 5000;
    while (!owner->key.math && GetTickCount64() < deadline) tick(true);
    if (!owner->key.math || owner->worker.wait(owner->key, std::chrono::seconds(5)).status != ai::Status::ready)
        return false;
    if (tick(false) || owner->logged) return false;
    invalidateSolver();
    {
        ai::ValidityFence::Mutation outer(inventoryFence);
        ai::ValidityFence::Mutation inner(inventoryFence);
        if (CopyLease{}) return false;
    }
    while (!owner->done && GetTickCount64() < deadline) {
        tick(true);
        Sleep(1);
    }
    const bool success = owner->logged == 1 && tick(true) && owner->logged == 1;
#ifdef DICE_ADVISOR_V11
    if (!owner->uiFresh || !std::strstr(owner->text.data(),
#ifdef DICE_ADVISOR_V13
#ifdef DICE_ADVISOR_V14
            "Combination +100"
#else
            "РљРѕРјР±РёРЅР°С†РёСЏ +100"
#endif
#else
            "Combo +100"
#endif
        )) return false;
    invalidateSolver();
    if (owner->uiFresh) return false;
#endif
#ifdef DICE_ADVISOR_V15
    s.target = 4000;
    s.score[0] = 200;
    const int liveFaces[]{6, 6, 5, 3, 6, 5};
    for (int i = 0; i < 6; ++i) s.dice[i].face = liveFaces[i];
    for (int i = 0; i < 2; ++i) {
        badges[i].equipped = true;
        badges[i].emptyItemHandle = false;
        badges[i].type = 0;
        badges[i].subtype = i == 0 ? 0 : 5;
        badges[i].rawCounter = 1;
    }
    const auto previousCache = owner->cacheGeneration;
    const auto liveDeadline = GetTickCount64() + 5000;
    while ((!owner->key.math || !owner->done) && GetTickCount64() < liveDeadline) {
        tick(true);
        Sleep(1);
    }
    if (!owner->done || owner->cacheGeneration == previousCache || owner->math.player != 200 ||
        !std::strstr(owner->text.data(), "Approximate advice: opponent badge ignored"))
        return false;
    const auto approximateKey = owner->key;
    badges[1].subtype = 2;
    while ((owner->key == approximateKey || !owner->done) && GetTickCount64() < liveDeadline) {
        tick(true);
        Sleep(1);
    }
    if (!owner->done || owner->key.game == approximateKey.game ||
        !std::strstr(owner->text.data(), "unsupported badge")) return false;
#ifdef DICE_ADVISOR_V16
    const auto blockedKey = owner->key;
    badges[0].rawCounter = 0;
    if (observedEffects(badges) != ai::Effects::none) return false;
    auto unknown = badges;
    unknown[0].rawCounter.reset();
    if (observedEffects(unknown) != ai::Effects::unsupported) return false;
    unknown = badges;
    unknown[1].type = 1;
    if (observedEffects(unknown) != ai::Effects::unsupported) return false;
    unknown = badges;
    unknown[0].subtype = 5;
    if (observedEffects(unknown) != ai::Effects::unsupported) return false;
    s.score[0] = 0;
    const int defenceFaces[]{6, 4, 5, 1, 4, 5};
    for (int i = 0; i < 6; ++i) s.dice[i].face = defenceFaces[i];
    const auto defenceDeadline = GetTickCount64() + 5000;
    while ((owner->key == blockedKey || !owner->done) && GetTickCount64() < defenceDeadline) {
        tick(true);
        Sleep(1);
    }
    if (!owner->done || owner->key.game == blockedKey.game || owner->math.player != 0 ||
        owner->math.effects != ai::Effects::none ||
        !std::strstr(owner->text.data(), "Combination +") ||
        std::strstr(owner->text.data(), "Approximate advice")) return false;
#endif
#endif
    owner = nullptr;
    return success;
}
#endif
