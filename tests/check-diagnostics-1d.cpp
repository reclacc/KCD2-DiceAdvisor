// SPDX-License-Identifier: GPL-3.0-only
#include "diagnostics_1d.h"
#include "observation_gate.h"

#include <cstdlib>
#include <latch>
#include <thread>

using dice::diagnostic::Publication;
using dice::diagnostic::Sample;

void require(bool condition)
{
    if (!condition) {
        std::abort();
    }
}

void sampleLifetime()
{
    Publication stream;
    Sample sample;
    sample.badges[0] = {true, 0, 0, 0};
    sample.badges[1].equipped = false;
    sample.cursor = {true, 4};
    const Sample unknown;
    // The test sample has no session at the early point and cannot be retained.
    require(!stream.accept(0, 3, 3, true, true, sample));
    require(!stream.accept(1, 3, 4, true, true, sample));
    require(stream.accept(1, 4, 4, true, true, unknown));
    require(stream.version() == 1);
    require(!stream.accept(1, 4, 4, false, false, sample));
    require(stream.accept(1, 4, 4, true, true, sample));
    require(sample.badges[0].rawCounter == 0 && !unknown.badges[0].rawCounter);
    require(sample.badges[1].equipped == false && !unknown.badges[1].equipped);
    require(sample.badges[0].equipped == true);

    // Independent cursor motion, without a change of base selection.
    sample.cursor.id = 5;
    require(stream.needsSample(false, sample));
    require(stream.accept(1, 4, 4, true, false, sample));
    require(!stream.accept(1, 4, 4, true, false, sample));
    sample.badges[0] = {};
    require(stream.accept(1, 4, 4, true, false, sample));
    require(sample.cursor.id == 5 && !sample.badges[0].equipped);
    stream.reset();
    require(stream.accept(2, 5, 5, true, true, unknown));
    require(stream.version() == 1 && stream.needsSample(false, sample));
    for (unsigned index = 1; index < 512; ++index) {
        require(stream.accept(2, 5, 5, true, true, sample));
    }
    require(!stream.needsSample(true, sample));
    require(!stream.accept(2, 5, 5, true, true, sample));
    stream.reset();
    require(stream.accept(3, 5, 5, true, true, unknown));
}

void concurrentCopyAndEnd()
{
    dice::ObservationGate gate;
    Publication stream;
    Sample sample;
    sample.cursor = {true, 3};
    std::latch copied(1);
    std::latch attempted(1);
    std::thread other([&] {
        copied.wait();
        const dice::ObservationGate::Call newer(gate);
        const dice::ObservationGate::Lease locked(gate);
        require(!locked);
        gate.invalidate();
        attempted.count_down();
    });
    {
        const dice::ObservationGate::Call first(gate);
        const dice::ObservationGate::Lease owner(gate);
        require(owner && first.current());
        copied.count_down();
        attempted.wait();
        require(!first.current());
        require(!stream.accept(1, first.resetGeneration(), gate.generation(), first.current(), true, sample));
    }
    other.join();

    // Sequential callback on a different worker may publish a fresh sample.
    std::thread next([&] {
        const dice::ObservationGate::Call fresh(gate);
        const dice::ObservationGate::Lease lock(gate);
        require(lock && fresh.current());
        require(stream.accept(2, fresh.resetGeneration(), gate.generation(), true, true, {}));
        require(stream.version() == 1);
    });
    next.join();
    require(gate.overlaps() == 1);
}

int main()
{
    require(dice::diagnostic::emptyBadgeItem({0, 0}, true));
    require(!dice::diagnostic::emptyBadgeItem({0, 0}, false));
    require(!dice::diagnostic::emptyBadgeItem({42, 0}, true));
    require(!dice::diagnostic::emptyBadgeItem({0, 42}, true));
    sampleLifetime();
    concurrentCopyAndEnd();
}
