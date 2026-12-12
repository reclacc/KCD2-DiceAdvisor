// SPDX-License-Identifier: GPL-3.0-only
// Included by dice_probe.cpp only in the separate 1D build.
struct DiagnosticLayout {
    Address badge{};
    Address item{};
    Address badgeClass{};
    bool cursor{};
    bool counter{};
#ifdef DICE_ADVISOR_DIAGNOSTICS_1D_V6
    bool emptyItemSentinels{};
#endif
} diagnosticLayout;

Address relativeCall(Address instruction)
{
    if (!layout.text.contains(instruction, 5) || read<uint8_t>(instruction) != 0xE8) {
        return 0;
    }
    return instruction + 5 + read<int32_t>(instruction + 1);
}

void resolveDiagnostics()
{
    // Match the actual MSVC shared_ptr accessor, and verify both typed item paths.
    const auto badgeAccessor = uniquePattern(layout.text,
        "48 83 EC 28 4C 8B C2 48 8D 91 88 01 00 00 49 8B C8 E8 ?? ?? ?? ?? 49 8B C0 48 83 C4 28 C3");
    const auto classGetter = uniquePattern(layout.text,
        "48 83 7F 48 00 48 0F 45 5F 48 48 8B C3 48 8B 5C 24 30");
    const auto typedConstructor = uniquePattern(layout.text,
        "40 53 48 83 EC 20 48 8B D9 E8 ?? ?? ?? ?? 83 C8 FF 89 83 B8 00 00 00 89 83 BC 00 00 00 48 8D 05 98 4C 62 02 48 89 03 "
        "48 8D 05 3E 4C 62 02 48 89 83 B0 00 00 00");
    const auto subtypeGetter = uniquePattern(layout.text,
        "40 53 48 83 EC 20 48 8B 49 18 48 85 C9 75 ?? 8D 41 0D");
    const auto item = uniqueVtable(layout.base, layout.data, ".?AVC_Item@entitymodule@wh@@");
    const auto badge = uniqueVtable(layout.base, layout.data, ".?AVC_DiceBadge@playermodule@wh@@");
    const auto badgeClass = uniqueVtable(layout.base, layout.data, ".?AUS_DiceBadgeItemClass@entitymodule@wh@@");
    if (badgeAccessor == layout.base + 0x2E8A108 && classGetter == layout.base + 0x4695EB &&
        subtypeGetter == layout.base + 0x2E89974 && typedConstructor && badgeClass && item && badge &&
        typedConstructor == layout.base + 0x159D5B4 &&
        typedConstructor + 36 + read<int32_t>(typedConstructor + 32) == badgeClass &&
        relativeCall(layout.base + 0x2E86FD9) == badgeAccessor &&
        relativeCall(layout.base + 0x2E86FE1) == subtypeGetter &&
        relativeCall(layout.base + 0x2E89988) == layout.base + 0x4695B4) {
        diagnosticLayout.badge = badge;
        diagnosticLayout.item = item;
        diagnosticLayout.badgeClass = badgeClass;
        diagnosticLayout.counter = uniquePattern(layout.text,
            "48 89 5C 24 10 55 56 57 48 8B EC 48 83 EC 40 83 79 30 00 41 8A F8 40 8A F2 48 8B D9")
            == layout.base + 0x2E8E170;
    }

#ifdef DICE_ADVISOR_DIAGNOSTICS_1D_V6
    // Type and subtype getters both take their invalid-enum branch when
    // the typed C_DiceBadge has no item. The ctor zeroes both handle words.
    const auto tierGetter = uniquePattern(layout.text,
        "40 53 48 83 EC 20 48 83 79 18 00 48 8B D9 75 ?? B8 03 00 00 00 EB ??");
    const auto defaultCtor = uniquePattern(layout.text,
        "48 C7 41 08 00 00 00 00 48 8D 05 ?? ?? ?? ?? 48 C7 41 10 00 00 00 00 "
        "48 8B D9 48 89 01 48 C7 41 18 00 00 00 00 48 C7 41 20 00 00 00 00");
    diagnosticLayout.emptyItemSentinels = diagnosticLayout.badge &&
        tierGetter == layout.base + 0x2E8991C && defaultCtor == layout.base + 0x2E7F312 &&
        defaultCtor + 15 + read<int32_t>(defaultCtor + 11) == diagnosticLayout.badge;
#endif
    const auto lookup = uniquePattern(layout.text,
        "48 89 5C 24 08 57 48 83 EC 20 83 B9 F0 04 00 00 00 48 8B DA 48 8B F9 7C ?? E8 ?? ?? ?? ?? "
        "4C 8B 80 F8 00 00 00 4C 2B 80 F0 00 00 00 49 C1 F8 04");
    const auto visual = uniquePattern(layout.text,
        "40 53 48 83 EC 20 48 8B 81 A0 04 00 00 48 8B D9 48 8B 88 08 01 00 00 48 8B 01 FF 50 20 48 63 40 58 48 83 C0 4B 48 03 C0 48 8B 04 C3");
    const auto cursorHandler = uniquePattern(layout.text,
        "48 8B 74 24 20 48 85 F6 74 ?? 48 8B 46 48 48 8B CF 8A 58 40 E8 ?? ?? ?? ?? "
        "48 8B 56 48 80 FB 01 48 8B C8 41 0F 95 C0 8B 52 28");
    diagnosticLayout.cursor = lookup == layout.base + 0x2E8B8CC && visual == layout.base + 0x2E8A604 &&
        cursorHandler == layout.base + 0x2E8FAB0 &&
        relativeCall(layout.base + 0x2E8FAAB) == lookup &&
        relativeCall(layout.base + 0x2E8B8E5) == layout.base + 0x2E8A604;
}

dice::diagnostic::Badge sampleBadge(Address player)
{
    dice::diagnostic::Badge result;
    if (!diagnosticLayout.badge) {
        return result;
    }
    try {
        const auto handle = readLive<std::array<Address, 2>>(player + 0x188);
        if (!handle[0] && !handle[1]) {
            result.equipped = false;
            return result;
        }
        const auto badge = handle[0];
        if (!badge || !handle[1] || readLive<Address>(badge) != diagnosticLayout.badge) {
            return result;
        }
#ifdef DICE_ADVISOR_DIAGNOSTICS_1D_V6
        const auto itemHandle = readLive<std::array<Address, 2>>(badge + 0x18);
        if (dice::diagnostic::emptyBadgeItem(itemHandle, diagnosticLayout.emptyItemSentinels)) {
            result.equipped = false;
            result.emptyItemHandle = true;
            return result;
        }
        const auto item = itemHandle[0];
#else
        const auto item = readLive<Address>(badge + 0x18);
#endif
        if (!item || readLive<Address>(item) != diagnosticLayout.item) {
            return result;
        }
        const auto itemClass = readLive<Address>(item + 0x48);
        if (!itemClass || readLive<Address>(itemClass) != diagnosticLayout.badgeClass) {
            return result;
        }
        const auto kind = readLive<std::array<int, 2>>(itemClass + 0xB8);
        if (kind[0] < 0 || kind[0] > 2 || kind[1] < 0 || kind[1] > 12) {
            return result;
        }
        result.equipped = true;
        result.type = kind[0];
        result.subtype = kind[1];
        if (diagnosticLayout.counter) {
            result.rawCounter = readLive<int>(badge + 0x30);
        }
    } catch (const UnreadableGameMemory&) {
        // Failure of the optional counter never changes the confirmed identity.
    }
    return result;
}

dice::diagnostic::Cursor sampleCursor(Address self, Address player, const Snapshot& snapshot)
{
    if (!diagnosticLayout.cursor) {
        return {};
    }
    try {
        const auto index = readLive<int>(self + 0x4F0);
        if (index < 0) {
            return {true, std::nullopt};
        }
        if (readLive<int>(player + 0x58) != snapshot.active) {
            return {};
        }
        const auto visuals = readLive<Address>(self + 0x4B0 + 16 * snapshot.active);
        if (!visuals) {
            return {};
        }
        const auto span = readLive<std::array<Address, 2>>(visuals + 0xF0);
        constexpr size_t stride = sizeof(Address) * 2;
        if (!span[0] || span[1] < span[0] || (span[1] - span[0]) % stride ||
            (span[1] - span[0]) / stride > snapshot.dice.size() ||
            static_cast<size_t>(index) >= (span[1] - span[0]) / stride) {
            return {};
        }
        const auto visual = readLive<Address>(span[0] + stride * index);
        if (!visual) {
            return {};
        }
        const auto model = readLive<Address>(visual + 0x48);
        if (!model || readLive<Address>(model) != layout.die) {
            return {};
        }
        const auto id = readLive<int>(model + 0x28);
        const auto begin = readLive<Address>(player + 0xD8);
        const auto end = readLive<Address>(player + 0xE0);
        if (!begin || end < begin || end - begin != snapshot.count * stride) {
            return {};
        }
        for (unsigned slot = 0; slot < snapshot.count; ++slot) {
            if (readLive<Address>(begin + slot * stride) == model &&
                snapshot.dice[slot].id == id && snapshot.dice[slot].state != 2) {
                return {true, id};
            }
        }
    } catch (const UnreadableGameMemory&) {
    }
    return {};
}

dice::diagnostic::Sample sampleDiagnostics(Address self, Address expectedModel, const Snapshot& snapshot)
{
    dice::diagnostic::Sample result;
#ifdef DICE_ADVISOR_V10
    CopyLease copy;
    if (!copy) return result;
#endif
    if ((!diagnosticLayout.badge && !diagnosticLayout.cursor) || !snapshot.playerTurn ||
        snapshot.active != 0 || snapshot.input != 5 || !snapshot.poolKnown) {
        return result;
    }
    Address model{};
    try {
        model = readLive<Address>(self + 0x4A0);
        if (model != expectedModel || !model || readLive<Address>(model) != layout.model) {
            return result;
        }
    } catch (const UnreadableGameMemory&) {
        return result;
    }
    for (unsigned side = 0; side < result.badges.size(); ++side) {
        try {
            const auto player = readLive<Address>(model + 0x20 + 0x10 * side);
            if (!player || readLive<Address>(player) != layout.player) {
                continue;
            }
            result.badges[side] = sampleBadge(player);
            if (side == 0) {
                result.cursor = sampleCursor(self, player, snapshot);
            }
        } catch (const UnreadableGameMemory&) {
            // One invalid player source must not hide the other player's data.
        }
    }
    return result;
}
