// SPDX-License-Identifier: GPL-3.0-only
#include "observation_gate.h"

#include <cstdlib>
#include <latch>
#include <thread>

void require(bool condition)
{
    if (!condition) {
        std::abort();
    }
}

void sequentialMigration()
{
    dice::ObservationGate gate;
    std::latch secondCanObserve(1);
    std::latch secondObserved(1);
    constexpr uintptr_t sameInstance = 42;
    uintptr_t sessionInstance = 0;
    unsigned publications = 0;
    std::thread second([&] {
        secondCanObserve.wait();
        const dice::ObservationGate::Call call(gate);
        const dice::ObservationGate::Lease lease(gate);
        require(lease && call.current() && sessionInstance == sameInstance);
        ++publications;
        secondObserved.count_down();
    });
    {
        const dice::ObservationGate::Call call(gate);
        const dice::ObservationGate::Lease lease(gate);
        require(lease && call.current());
        sessionInstance = sameInstance;
        ++publications;
    }
    secondCanObserve.count_down();
    secondObserved.wait();
    second.join();
    require(publications == 2 && gate.overlaps() == 0 && gate.busy() == 0);
}

void overlappingOriginalAndObservation()
{
    dice::ObservationGate gate;
    const dice::ObservationGate::Call first(gate);
    const dice::ObservationGate::Lease reading(gate);
    require(reading && first.current());
    std::thread second([&] {
        const dice::ObservationGate::Call overlapping(gate);
        require(!overlapping.current());
        const dice::ObservationGate::Lease rejected(gate);
        require(!rejected);
        gate.countBusyObservation();
    });
    second.join();
    // The overlap is detectable even after the second callback has exited.
    require(!first.current() && gate.overlaps() == 1 && gate.busy() == 1);
}

void sessionEndsDuringPublication()
{
    dice::ObservationGate gate;
    std::latch publicationStarted(1);
    std::latch resetRequested(1);
    unsigned events[2]{};
    unsigned eventCount = 0;
    std::thread lifecycle([&] {
        publicationStarted.wait();
        gate.invalidate();
        {
            const dice::ObservationGate::Lease ending(gate);
            require(!ending);
        }
        resetRequested.count_down();
    });
    {
        const dice::ObservationGate::Call call(gate);
        const dice::ObservationGate::Lease publication(gate);
        require(publication && call.current());
        publicationStarted.count_down();
        resetRequested.wait();
        require(!call.current());
        // A publication already committed under its lease precedes session end.
        events[eventCount++] = 1;
    }
    lifecycle.join();
    {
        const dice::ObservationGate::Lease ending(gate);
        require(static_cast<bool>(ending));
        events[eventCount++] = 2;
    }
    require(eventCount == 2 && events[0] == 1 && events[1] == 2);

    const dice::ObservationGate::Call inFlight(gate);
    gate.invalidate();
    require(!inFlight.current());
}

int main()
{
    sequentialMigration();
    overlappingOriginalAndObservation();
    sessionEndsDuringPublication();
}
