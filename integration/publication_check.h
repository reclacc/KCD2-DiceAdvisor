// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "advisor.h"
#include "validity.h"

namespace kcd2::integration {

// Evidence copied on an already validated Update. No game address or cursor.
struct PublicationObservation {
    Key key;
    ValidityFence::Ticket ticket;
    std::uint64_t modelToken;
    MathState math;
};

// A successful check authorizes a historical observation at this boundary.
// It does not grant validity to subsequent readers of the recorded event.
inline bool confirmedAtUpdate(const PublicationObservation& requested, const Result& result,
                              const PublicationObservation& freshlyRead, const ValidityFence& fence)
{
    return freshlyRead.math.ready && requested.modelToken != 0 &&
           requested.modelToken == freshlyRead.modelToken && requested.key == freshlyRead.key &&
           requested.key == result.key && result.status == Status::ready &&
           requested.ticket == freshlyRead.ticket && requested.math == freshlyRead.math &&
           fence.current(freshlyRead.ticket);
}

} // namespace kcd2::integration
