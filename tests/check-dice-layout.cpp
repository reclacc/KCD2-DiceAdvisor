// SPDX-License-Identifier: GPL-3.0-only
#include "dice_probe.h"

#include <cstdio>

bool recordProbe(const char* event, const char* fields) noexcept
{
    std::printf("{\"event\":\"%s\"%s}\n", event, fields);
    return true;
}

int wmain(int argc, wchar_t** argv)
{
    if (argc != 2) {
        return 2;
    }
    // Map the image for relocations and RTTI inspection without running its code.
    const HMODULE image = LoadLibraryExW(argv[1], nullptr, DONT_RESOLVE_DLL_REFERENCES);
    if (!image) {
        std::fprintf(stderr, "Image mapping failed: %lu\n", GetLastError());
        return 2;
    }
    const bool resolved = dice::resolve(image) && dice::originalSlot();
#ifdef DICE_ADVISOR_ACTION_CONTEXT
    const bool inventoryStop = dice::inventoryStopSource();
    std::printf("Inventory action Stop resolved: %s\n", inventoryStop ? "yes" : "no");
#endif
#ifdef DICE_ADVISOR_DIAGNOSTICS_1D
    const auto sources = dice::diagnosticSources();
    std::printf("1D source bitmask: %u (badge=1, raw counter=2, cursor=4)\n", sources);
#endif
#ifdef DICE_ADVISOR_TRANSITIONS_V7
    const bool transitionResolved = dice::transitionSource();
    std::printf("Transition dispatcher resolved: %s\n", transitionResolved ? "yes" : "no");
#endif
    FreeLibrary(image);
#ifdef DICE_ADVISOR_ACTION_CONTEXT
    if (!inventoryStop) {
        return 6;
    }
#endif
#ifdef DICE_ADVISOR_TRANSITIONS_V7
    if (!transitionResolved) {
        return 4;
    }
#endif
#ifdef DICE_ADVISOR_DIAGNOSTICS_1D
#ifdef DICE_ADVISOR_DIAGNOSTICS_1D_V6
    constexpr unsigned expectedSources = 15;
#else
    constexpr unsigned expectedSources = 7;
#endif
    if (sources != expectedSources) {
        return 3;
    }
#endif
#ifdef DICE_ADVISOR_TRANSITIONS_TEST
    if (!dice::testDispatcherAccounting()) {
        return 5;
    }
    std::puts("Observed same-thread reentry and concurrent dispatcher separately");
#endif

    std::puts(resolved ? "Native signatures, RTTI and original Update slot verified" : "Native resolver rejected the image");
    return resolved ? 0 : 1;
}
