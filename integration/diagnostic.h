// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "advisor.h"

#include <iosfwd>

namespace kcd2::integration {

enum class DiagnosticEvent { request, result, cancelled, discarded, incomplete, unsupported, error };

DiagnosticEvent terminalEvent(const Result& result) noexcept;

// For a consumer off the game thread. The caller supplies the immutable input
// for this key, and reports a discard only after observing that outcome.
void writeDiagnostic(std::ostream& out, DiagnosticEvent event, const GameSnapshot& snapshot,
                     const Settings& settings, const Result* result = nullptr, Counters counters = {});

} // namespace kcd2::integration
