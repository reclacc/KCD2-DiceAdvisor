// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <Windows.h>

namespace dice {
bool resolve(HMODULE game);
#ifdef DICE_ADVISOR_ACTION_CONTEXT
bool inventoryStopSource() noexcept;
#endif
#ifdef DICE_ADVISOR_TRANSITIONS_V7
bool transitionSource() noexcept;
#endif
#ifdef DICE_ADVISOR_TRANSITIONS_TEST
bool testDispatcherAccounting();
#endif
bool originalSlot() noexcept;
#ifdef DICE_ADVISOR_DIAGNOSTICS_1D
unsigned diagnosticSources() noexcept;
#endif
bool start() noexcept;
bool endFrame() noexcept;
void stopMonitoring() noexcept;
void reset() noexcept;
bool autoDicePresent() noexcept;
}
bool recordProbe(const char* event, const char* jsonFields = "") noexcept;
