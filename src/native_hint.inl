// SPDX-License-Identifier: GPL-3.0-only
// Only called from the KCSE PostUpdate task, with the observation lease.
bool hintSignatures{};

#ifndef DICE_ADVISOR_V12
void drawAdvisorFrame()
{
    if (!hintSignatures || !enabled.load() || GetCurrentThreadId() != installerThread) return;
    OwnerLease lease;
    if (!lease.acquired || !owner || !owner->uiFresh) return;
    auto& advice = *owner;
    advice.uiFresh = false;
    auto current = [&] {
        return advice.epoch == invalidations.load() &&
               advice.generation == observationGate.generation() &&
               advice.uiStamp == observationGate.callbackStamp() &&
               advice.stamp == dispatchStamp.load() && inventoryFence.current(advice.uiTicket);
    };
    if (!current()) return;

    try {
        const auto renderer = readLive<Address>(layout.base + 0x492D908);
        if (!renderer) return;
        const auto table = readLive<Address>(renderer);
        if (readLive<Address>(table + 199 * sizeof(Address)) != layout.base + 0x3D433C) return;
        const auto renderThreads = readLive<Address>(renderer + 0xF8);
        const auto tid = GetCurrentThreadId();
        if (!renderThreads || (tid != readLive<DWORD>(renderThreads + 0xF0) &&
                               tid != readLive<DWORD>(renderThreads + 0xF4))) return;
        using GetAux = void*(*)(Address);
        auto* aux = reinterpret_cast<GetAux>(layout.base + 0x3D433C)(renderer);
        if (!aux || !current()) return;
        using DrawLabel = void(*)(void*, float, float, float, const float*, bool, const char*, ...);
        constexpr float color[]{1.0f, 0.94f, 0.78f, 1.0f};
        reinterpret_cast<DrawLabel>(layout.base + 0x374DBA0)(
            aux, 24.0f, 112.0f, 1.25f, color, false, "%s", advice.text.data());
        static bool logged{};
        if (!logged) {
            logged = true;
            recordProbe("advisor_ui_draw_submitted");
        }
    } catch (const UnreadableGameMemory&) {
        // Renderer unavailable for this frame.
    }
}
#else
void reportUiSkip(const char* reason) noexcept
{
    // Called with the observation lease or from the producer holding the owner lease.
    static SRWLOCK diagnosticLock = SRWLOCK_INIT;
    if (!TryAcquireSRWLockExclusive(&diagnosticLock)) return;
    static std::array<const char*, 24> reported{};
    const auto empty = std::find(reported.begin(), reported.end(), nullptr);
    if (empty != reported.end() && std::find(reported.begin(), empty, reason) == empty) {
        *empty = reason;
        char fields[128];
        sprintf_s(fields, ",\"reason\":\"%s\"", reason);
        recordProbe("advisor_ui_skipped", fields);
    }
    ReleaseSRWLockExclusive(&diagnosticLock);
}

void drawAdvisorFrame()
{
#ifdef DICE_ADVISOR_V13
    if (!advisorOptions.enabled) return;
#endif
    if (!hintSignatures) return reportUiSkip("signatures_unresolved");
    if (!enabled.load()) return reportUiSkip("observer_disabled");

    try {
        const auto renderer = readLive<Address>(layout.base + 0x492D908);
        if (!renderer) return reportUiSkip("renderer_unavailable");
        const auto table = readLive<Address>(renderer);
        if (!table || readLive<Address>(table + 199 * sizeof(Address)) != layout.base + 0x3D433C)
            return reportUiSkip("renderer_slot_mismatch");
        if (!readLive<Address>(renderer + 0xF8)) return reportUiSkip("renderer_context_unavailable");

        // PostUpdate is the submission context. The original getter selects
        // the embedded context or its native cross-thread queue for this caller.
        using GetAux = void*(*)(Address);
        auto* aux = reinterpret_cast<GetAux>(layout.base + 0x3D433C)(renderer);
        if (!aux) return reportUiSkip("aux_context_unavailable");
        const auto auxTable = readLive<Address>(reinterpret_cast<Address>(aux));
        if (!auxTable || !layout.text.contains(readLive<Address>(auxTable + 0x110), 1))
            return reportUiSkip("aux_text_slot_mismatch");

        using DrawLabel = void(*)(void*, float, float, float, const float*, bool, const char*, ...);
        const auto draw = reinterpret_cast<DrawLabel>(layout.base + 0x374DBA0);
        constexpr float color[]{1.0f, 0.94f, 0.78f, 1.0f};
#ifdef DICE_ADVISOR_UI_TEST
        draw(aux, 24.0f, 82.0f, 1.25f, color, false, "%s", "DICE ADVISOR TEST");
        static bool testLogged{};
        if (!testLogged) {
            testLogged = true;
            recordProbe("advisor_ui_test_submitted");
        }
#endif
        OwnerLease lease;
        if (!lease.acquired) return reportUiSkip("owner_busy");
        if (!owner || !owner->text[0]) return reportUiSkip("no_result");
        auto& advice = *owner;
        if (!advice.uiFresh) return reportUiSkip("result_not_verified_for_frame");
        advice.uiFresh = false;
        if (advice.epoch != invalidations.load() || advice.generation != observationGate.generation())
            return reportUiSkip("result_invalidated");
        if (advice.uiStamp != observationGate.callbackStamp())
            return reportUiSkip("update_after_verification");
        if (advice.stamp != dispatchStamp.load() || !inventoryFence.current(advice.uiTicket))
            return reportUiSkip("native_transition_after_verification");
#ifdef DICE_ADVISOR_V13
        const float x = static_cast<float>(advisorOptions.x);
        float y = static_cast<float>(advisorOptions.y);
        const float scale = advisorOptions.sizePercent / 100.0f;
        const char* line = advice.text.data();
        while (*line) {
            const char* end = std::strchr(line, '\n');
            const int length = static_cast<int>(end ? end - line : std::strlen(line));
            draw(aux, x, y, scale, color, false, "%.*s", length, line);
            y += 14.0f * scale;
            if (!end) break;
            line = end + 1;
        }
#ifdef DICE_ADVISOR_V14
        if (advice.cursorId && advice.recommendedCount) {
            const auto die = std::find_if(advice.math.dice.begin(), advice.math.dice.end(),
                [&](const auto& candidate) { return candidate.id == *advice.cursorId; });
            if (die != advice.math.dice.end() &&
                (die->state == ai::DieState::available || die->state == ai::DieState::selected)) {
                const auto end = advice.recommendedIds.begin() + advice.recommendedCount;
                const bool recommended = std::find(advice.recommendedIds.begin(), end, die->id) != end;
                const bool selected = die->state == ai::DieState::selected;
                constexpr float green[]{0.65f, 1.0f, 0.65f, 1.0f};
                constexpr float amber[]{1.0f, 0.72f, 0.38f, 1.0f};
                draw(aux, x, y, scale, recommended ? green : selected ? amber : color,
                     false, "#%d: %s", die->id, cursorInstruction(recommended, selected));
            }
        }
#else
        if (advice.cursorId) {
            draw(aux, x, y, scale, color, false,
                 advisorOptions.russian ? "РџРѕРґ РєСѓСЂСЃРѕСЂРѕРј: #%d" : "Under cursor: #%d", *advice.cursorId);
        }
#endif
#else
        draw(aux, 24.0f, 112.0f, 1.25f, color, false, "%s", advice.text.data());
#endif
        static bool logged{};
        if (!logged) {
            logged = true;
            recordProbe("advisor_ui_draw_submitted");
        }
    } catch (const UnreadableGameMemory&) {
        reportUiSkip("unreadable_renderer_context");
    }
}
#endif
