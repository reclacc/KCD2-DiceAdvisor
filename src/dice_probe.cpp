// SPDX-License-Identifier: GPL-3.0-only
#include "dice_probe.h"
#ifdef DICE_ADVISOR_V13
#include "advisor_options.h"
#endif
#ifdef DICE_ADVISOR_V10
#include "diagnostic.h"
#include "validity.h"
#include <memory>
#endif
#include "observation_gate.h"
#ifdef DICE_ADVISOR_DIAGNOSTICS_1D
#include "diagnostics_1d.h"
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <sstream>
#include <string_view>
#include <vector>
#ifdef DICE_ADVISOR_TRANSITIONS_TEST
#include <latch>
#include <thread>
#endif

namespace {
#include "dice_patterns.inl"

using Address = uintptr_t;
using Update = void (*)(void*, float);
constexpr unsigned updateSlot = 14;
constexpr unsigned gateSlot = 47;

template<class T>
T read(Address address)
{
    T result;
    std::memcpy(&result, reinterpret_cast<const void*>(address), sizeof result);
    return result;
}

struct Section {
    Address begin;
    Address end;

    bool contains(Address address, size_t size) const
    {
        return address >= begin && address <= end && size <= end - address;
    }
};

Address uniquePattern(Section text, std::string_view pattern)
{
    std::vector<int> bytes;
    for (size_t index = 0; index < pattern.size(); index += 3) {
        const auto token = pattern.substr(index, 2);
        unsigned value = 0;
        if (token == "??") {
            bytes.push_back(-1);
        } else {
            const auto result = std::from_chars(token.data(), token.data() + token.size(), value, 16);
            if (result.ec != std::errc{} || result.ptr != token.data() + token.size()) {
                return 0;
            }
            bytes.push_back(static_cast<int>(value));
        }
    }
    if (bytes.empty() || bytes.front() == -1 || !text.contains(text.begin, bytes.size())) {
        return 0;
    }
    const Address last = text.end - bytes.size();
    Address match = 0;
    for (Address cursor = text.begin; cursor <= last; ++cursor) {
        const auto* found = std::memchr(reinterpret_cast<const void*>(cursor), bytes.front(),
                                        last - cursor + 1);
        if (!found) {
            break;
        }
        cursor = reinterpret_cast<Address>(found);
        const auto* current = reinterpret_cast<const unsigned char*>(found);
        if (std::equal(bytes.begin(), bytes.end(), current,
                       [](int expected, unsigned char byte) { return expected == -1 || expected == byte; })) {
            if (match) {
                return 0;
            }
            match = cursor;
        }
    }
    return match;
}

Address uniqueVtable(Address base, std::span<const Section> data, const char* name, uint32_t thisOffset = 0)
{
    Address descriptor = 0;
    const size_t length = std::strlen(name) + 1;
    for (const auto& range : data) {
        for (auto cursor = range.begin + 16; range.contains(cursor, length); ++cursor) {
            const auto* candidate = std::memchr(reinterpret_cast<const void*>(cursor), '.',
                                               range.end - cursor - length + 1);
            if (!candidate) {
                break;
            }
            cursor = reinterpret_cast<Address>(candidate);
            if (std::memcmp(candidate, name, length) == 0) {
                if (descriptor) {
                    return 0;
                }
                descriptor = cursor - 16;
            }
        }
    }
    if (!descriptor) {
        return 0;
    }

    Address table = 0;
    for (const auto& range : data) {
        for (auto col = range.begin; range.contains(col, 24); col += 4) {
            if (read<uint32_t>(col + 12) != descriptor - base ||
                read<uint32_t>(col) != 1 || read<uint32_t>(col + 4) != thisOffset ||
                read<uint32_t>(col + 20) != col - base) {
                continue;
            }
            for (const auto& pointers : data) {
                for (auto ptr = pointers.begin; pointers.contains(ptr, 16); ptr += 8) {
                    if (read<Address>(ptr) == col) {
                        if (table) {
                            return 0;
                        }
                        table = ptr + sizeof(Address);
                    }
                }
            }
        }
    }
    return table;
}

#ifdef DICE_ADVISOR_TRANSITIONS_V7
using Dispatch = void (*)(void*, void*);
constexpr unsigned dispatchSlot = 19;
constexpr uint64_t dispatchEntry = (uint64_t{1} << 32) + 1;
std::atomic<Dispatch> originalDispatch{nullptr};
std::atomic<uint64_t> dispatchStamp{0};
std::atomic<uint64_t> dispatchOverlaps{0};
std::atomic<DWORD> dispatchTid{0};
std::atomic<Address> dispatchModelToken{0};
std::atomic<bool> dispatchInstalled{false};
Address dispatchSalt{};

#ifdef DICE_ADVISOR_TRANSITIONS_V8
struct DispatchCompletion {
    uint64_t sameThread{};
    uint64_t crossThread{};
    uint64_t completed{};
    Address modelToken{};
    DWORD tid{};
    uint32_t before{};
    uint32_t after{};
    bool operator==(const DispatchCompletion&) const = default;
};
thread_local unsigned dispatchDepth = 0;
std::atomic<unsigned> activeDispatchRoots{0};
std::atomic<uint64_t> sameThreadEntries{0};
std::atomic<uint64_t> crossThreadRoots{0};
std::atomic<uint64_t> completedRoots{0};
std::atomic<uint64_t> completedPhases{0};
std::atomic<Address> completedModelToken{0};
std::atomic<DWORD> completedTid{0};

uint32_t copyDispatchPhase(Address model) noexcept;

DispatchCompletion loadDispatchCompletion() noexcept
{
    const auto phases = completedPhases.load(std::memory_order_relaxed);
    return {sameThreadEntries.load(), crossThreadRoots.load(), completedRoots.load(),
            completedModelToken.load(), completedTid.load(),
            static_cast<uint32_t>(phases >> 32), static_cast<uint32_t>(phases)};
}
#endif

void dispatchHook(void* delegate, void* request)
{
    struct Scope {
        Scope() noexcept
        {
            if (static_cast<uint32_t>(dispatchStamp.fetch_add(dispatchEntry)) != 0) {
                dispatchOverlaps.fetch_add(1, std::memory_order_relaxed);
            }
        }
        ~Scope() { dispatchStamp.fetch_sub(1); }
    } scope;
    const auto original = originalDispatch.load(std::memory_order_acquire);
    dispatchTid.store(GetCurrentThreadId(), std::memory_order_relaxed);
    dispatchModelToken.store((reinterpret_cast<Address>(delegate) - 0x18) ^ dispatchSalt,
                             std::memory_order_relaxed);
#ifdef DICE_ADVISOR_TRANSITIONS_V8
    struct Depth {
        Depth() { ++dispatchDepth; }
        ~Depth() { --dispatchDepth; }
    } depth;
    if (dispatchDepth > 1) {
        sameThreadEntries.fetch_add(1, std::memory_order_relaxed);
        original(delegate, request);
        return;
    }
    const auto crossBefore = crossThreadRoots.load();
    struct Root {
        const unsigned prior = activeDispatchRoots.fetch_add(1);
        ~Root() { activeDispatchRoots.fetch_sub(1); }
    } root;
    if (root.prior) {
        crossThreadRoots.fetch_add(1, std::memory_order_relaxed);
        original(delegate, request);
        return;
    }
    const auto model = reinterpret_cast<Address>(delegate) - 0x18;
    const auto before = copyDispatchPhase(model);
    original(delegate, request);
    const auto after = copyDispatchPhase(model);
    completedModelToken.store(model ^ dispatchSalt, std::memory_order_relaxed);
    completedTid.store(GetCurrentThreadId(), std::memory_order_relaxed);
    const auto phases = crossThreadRoots.load() == crossBefore &&
        static_cast<uint32_t>(dispatchStamp.load()) == 1 && before && after
        ? (uint64_t{before} << 32) | after : 0;
    completedPhases.store(phases, std::memory_order_relaxed);
    completedRoots.fetch_add(1, std::memory_order_relaxed);
#else
    original(delegate, request);
#endif
}

struct TransitionSample {
    uint64_t stamp{};
    uint64_t overlaps{};
    Address modelToken{};
    Address lastDispatchToken{};
    DWORD lastTid{};
    uint32_t ordinal{};
#ifdef DICE_ADVISOR_TRANSITIONS_V8
    DispatchCompletion completion{};
#endif
    bool operator==(const TransitionSample&) const = default;
};
#endif

struct Layout {
    Address base{};
    Section text{};
    Address table{};
    Address model{};
    Address player{};
    Address die{};
    Address playerTurn{};
    Address update{};
#ifdef DICE_ADVISOR_ACTION_CONTEXT
    Address inventoryAction{};
    Address inventoryStop{};
#endif
#ifdef DICE_ADVISOR_TRANSITIONS_V7
    Address delegate{};
    Address dispatch{};
#endif
    std::vector<Section> data;
} layout;

#ifdef DICE_ADVISOR_ACTION_CONTEXT
#ifdef DICE_ADVISOR_V10
namespace ai = kcd2::integration;
ai::ValidityFence inventoryFence;
SRWLOCK copyLock = SRWLOCK_INIT;
struct CopyLease {
    bool acquired = TryAcquireSRWLockShared(&copyLock) != 0;
    ~CopyLease() { if (acquired) ReleaseSRWLockShared(&copyLock); }
    explicit operator bool() const { return acquired && inventoryFence.capture().has_value(); }
};
Address startupTable{};
void invalidateSolver() noexcept;
#endif
using StopAction = void (*)(void*, int32_t);
std::atomic<StopAction> originalInventoryStop{};
std::atomic<uint64_t> inventoryStopCount{};
std::atomic<uint64_t> inventoryStopContext{};
thread_local bool insideDiceUpdate = false;
unsigned inventoryCallbackRegistration(void* self) noexcept;

void inventoryStopHook(void* self, int32_t reason)
{
#ifdef DICE_ADVISOR_V10
    ai::ValidityFence::Mutation stop(inventoryFence);
    // Drain in-flight copies. No lock is held across any native callback.
    AcquireSRWLockExclusive(&copyLock);
    ReleaseSRWLockExclusive(&copyLock);
    invalidateSolver();
#endif
    const uint64_t context = (uint64_t{GetCurrentThreadId()} << 4) |
                             (uint64_t{inventoryCallbackRegistration(self)} << 2) |
                             (insideDiceUpdate ? 2 : 0) | (dispatchDepth ? 1 : 0);
    originalInventoryStop.load(std::memory_order_acquire)(self, reason);
    inventoryStopContext.store(context);
    inventoryStopCount.fetch_add(1);
}

bool installInventoryStopObserver() noexcept
{
    if (!dice::inventoryStopSource()) {
        return false;
    }
    auto* slot = reinterpret_cast<void* volatile*>(layout.inventoryAction + 2 * sizeof(Address));
    DWORD protection{};
    if (!VirtualProtect(const_cast<void**>(slot), sizeof(void*), PAGE_READWRITE, &protection)) {
        return false;
    }
    originalInventoryStop.store(reinterpret_cast<StopAction>(layout.inventoryStop), std::memory_order_release);
    auto* original = reinterpret_cast<void*>(layout.inventoryStop);
    auto* observer = reinterpret_cast<void*>(&inventoryStopHook);
    const bool swapped = InterlockedCompareExchangePointer(slot, observer, original) == original;
    DWORD ignored{};
    if (!VirtualProtect(const_cast<void**>(slot), sizeof(void*), protection, &ignored)) {
        if (swapped) {
            InterlockedCompareExchangePointer(slot, original, observer);
            VirtualProtect(const_cast<void**>(slot), sizeof(void*), protection, &ignored);
        }
        return false;
    }
    return swapped;
}

void emitInventoryStopContext()
{
    // Called with the existing observation lease. The newest sample may
    // supersede earlier Stop returns, but the count includes all returns.
    static uint64_t last{};
    static unsigned emitted{};
    const auto count = inventoryStopCount.load();
    if (count == last || emitted >= 32) {
        return;
    }
    last = count;
    ++emitted;
    const auto context = inventoryStopContext.load();
    std::ostringstream fields;
    const auto registration = (context >> 2) & 3;
    fields << ",\"stop_returns\":" << count << ",\"sampled_stop_tid\":" << (context >> 4)
           << ",\"dice_callback_registered_on_entry\":"
           << (registration == 1 ? "false" : registration == 2 ? "true" : "null")
           << ",\"inside_update_on_stop_thread\":" << ((context & 2) ? "true" : "false")
           << ",\"inside_dispatch_on_stop_thread\":" << ((context & 1) ? "true" : "false");
    recordProbe("dice_inventory_stop_context", fields.str().c_str());
}
#endif

struct Die {
    int id{};
    int face{};
    uint8_t state{};
    bool jokerSide{};
    std::optional<std::array<float, 6>> weights;
    bool operator==(const Die&) const = default;
};

struct Snapshot {
    uint32_t phaseRva{};
    int input{};
    int active{-1};
    bool playerTurn{};
    int target{};
    std::array<int, 2> score{};
    std::array<int, 2> turn{};
    unsigned count{};
    bool poolKnown{};
    std::array<Die, 7> dice{};
#ifdef DICE_ADVISOR_TRANSITIONS_V7
    std::optional<TransitionSample> transitions;
#endif
    bool operator==(const Snapshot&) const = default;
};

enum class ReadResult { absent, invalid, valid };

struct UnreadableGameMemory {};

template<class T>
T readLive(Address address)
{
    T value{};
    SIZE_T copied = 0;
    if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                           &value, sizeof value, &copied) || copied != sizeof value) {
        throw UnreadableGameMemory{};
    }
    return value;
}

#ifdef DICE_ADVISOR_ACTION_CONTEXT
unsigned inventoryCallbackRegistration(void* self) noexcept
{
    try {
        // I_ActionImpl starts at +0x10. The original Stop passes the
        // signal at primary +0x18 to its synchronous delegate emitter.
        const auto secondary = reinterpret_cast<Address>(self);
        if (readLive<Address>(secondary - 0x10) != layout.base + 0x473F510) {
            return 0;
        }
        const auto records = readLive<Address>(secondary + 8);
        const auto count = records > 4 ? readLive<uint16_t>(records - 4) : 0;
        if (!records || count > 8) {
            return 0;
        }
        for (int i = 0; i < count; ++i) {
            if (readLive<Address>(records + (2 * i + 1) * sizeof(Address)) == layout.base + 0x2E91988) {
                return 2;
            }
        }
        return 1;
    } catch (const UnreadableGameMemory&) {
        return 0;
    }
}
#endif
#ifdef DICE_ADVISOR_TRANSITIONS_V8
uint32_t copyDispatchPhase(Address model) noexcept
{
    try {
        if (!model || readLive<Address>(model) != layout.model) {
            return 0;
        }
        const auto state = readLive<Address>(model + 0x108);
        const auto table = state ? readLive<Address>(state) : 0;
        if (table < layout.base || table - layout.base > UINT32_MAX ||
            !std::any_of(layout.data.begin(), layout.data.end(), [table](const Section& section) {
                return section.contains(table, sizeof(Address));
            }) || !layout.text.contains(readLive<Address>(table), 1)) {
            return 0;
        }
        return static_cast<uint32_t>(table - layout.base);
    } catch (const UnreadableGameMemory&) {
        return 0;
    }
}
#endif

ReadResult capture(Address self, Snapshot& result, Address* modelIdentity)
{
#ifdef DICE_ADVISOR_V10
    CopyLease copy;
    if (!copy) return ReadResult::absent;
#endif
    if (readLive<Address>(self) != layout.table) {
        return ReadResult::invalid;
    }
    const auto model = readLive<Address>(self + 0x4A0);
    if (modelIdentity) {
        *modelIdentity = model;
    }
    if (!model) {
        return ReadResult::absent;
    }
    if (readLive<Address>(model) != layout.model) {
        return ReadResult::invalid;
    }

#ifdef DICE_ADVISOR_TRANSITIONS_V7
    if (dispatchInstalled.load(std::memory_order_acquire)) {
        const auto stamp = dispatchStamp.load();
        if (static_cast<uint32_t>(stamp) != 0) {
            return ReadResult::absent;
        }
        try {
            result.transitions = TransitionSample{stamp, dispatchOverlaps.load(), model ^ dispatchSalt,
                                                  dispatchModelToken.load(), dispatchTid.load(),
                                                  readLive<uint32_t>(model + 0x11C)};
#ifdef DICE_ADVISOR_TRANSITIONS_V8
            result.transitions->completion = loadDispatchCompletion();
#endif
        } catch (const UnreadableGameMemory&) {
            // The optional ordinal does not decide whether the base layout is valid.
        }

    }
#endif

    const std::array players{readLive<Address>(model + 0x20), readLive<Address>(model + 0x30)};
    const auto state = readLive<Address>(model + 0x108);
    if (!players[0] || !players[1] || !state) {
        return ReadResult::absent;
    }
    if (players[0] == players[1] || readLive<Address>(players[0]) != layout.player ||
        readLive<Address>(players[1]) != layout.player) {
        return ReadResult::invalid;
    }

    const auto phase = readLive<Address>(state);
    if (phase < layout.base || phase - layout.base > UINT32_MAX ||
        !std::any_of(layout.data.begin(), layout.data.end(), [phase](const Section& section) {
            return section.contains(phase, sizeof(Address));
        }) ||
        !layout.text.contains(readLive<Address>(phase), 1)) {
        return ReadResult::invalid;
    }
    result.phaseRva = static_cast<uint32_t>(phase - layout.base);
    result.playerTurn = phase == layout.playerTurn;
    const auto active = readLive<Address>(state + 0x18);
    for (unsigned index = 0; index < players.size(); ++index) {
        if (active == players[index]) {
            result.active = static_cast<int>(index);
        }
        result.score[index] = readLive<int>(players[index] + 0x30);
        result.turn[index] = readLive<int>(players[index] + 0x18);
        if (result.score[index] < 0 || result.turn[index] < 0) {
            return ReadResult::invalid;
        }
    }

    result.input = readLive<int>(self + 0x498);
    result.target = readLive<int>(model + 0x100);
    if (result.target <= 0 || result.target > 100000) {
        return ReadResult::invalid;
    }
    if (result.active < 0) {
        return ReadResult::valid;
    }
    const auto player = players[result.active];
    const auto begin = readLive<Address>(player + 0xD8);
    const auto end = readLive<Address>(player + 0xE0);
    constexpr size_t entrySize = 2 * sizeof(Address); // MSVC x64 shared_ptr in this game build.
    if (end < begin || (end - begin) % entrySize || (end - begin) / entrySize > result.dice.size() ||
        (end != begin && (!begin || begin % alignof(Address)))) {
        return ReadResult::invalid;
    }

    result.count = static_cast<unsigned>((end - begin) / entrySize);
    result.poolKnown = true;
    for (unsigned index = 0; index < result.count; ++index) {
        const auto object = readLive<Address>(begin + entrySize * index);
        if (!object || readLive<Address>(object) != layout.die) {
            return ReadResult::invalid;
        }
        auto& die = result.dice[index];
        die.id = readLive<int>(object + 0x28);
        die.state = readLive<uint8_t>(object + 0x40);
        const auto face = readLive<int>(object + 0x58);
        if (face < 0 || face > 5 || die.state > 2) {
            return ReadResult::invalid;
        }
        die.jokerSide = readLive<int>(object + 0xA0) == 6;
        die.face = (face == 0 && die.jokerSide) ? 0 : face + 1;
        const auto weights = readLive<std::array<float, 6>>(object + 0x88);
        const bool validWeights = std::all_of(weights.begin(), weights.end(),
            [](float value) { return std::isfinite(value) && value >= 0; });
        if (validWeights && std::any_of(weights.begin(), weights.end(), [](float value) { return value > 0; })) {
            die.weights = weights;
        }
    }
    return ReadResult::valid;
}

ReadResult captureChecked(Address self, Snapshot& result, Address* modelIdentity = nullptr)
{
    __try {
        return capture(self, result, modelIdentity);
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ?
                  EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return ReadResult::invalid;
    }
}

#ifdef DICE_ADVISOR_DIAGNOSTICS_1D
#include "diagnostics_1d.inl"
dice::diagnostic::Publication diagnosticPublication;
unsigned baseRevision = 0;
bool diagnosticPublicationEnabled = true;
#endif

std::atomic<Update> originalUpdate{nullptr};
std::atomic<bool> enabled{false};
dice::ObservationGate observationGate;
uint64_t appliedReset = 0;
uint64_t discardedCaptures = 0;
DWORD installerThread = 0;
DWORD lastObservationThread = 0;
Address instanceSalt = 0;
std::optional<Address> activeInstance;
ULONGLONG lastUpdate = 0;
unsigned session = 0;
std::optional<Snapshot> previous;
struct ThreadTrace {
    DWORD tid{};
    uint64_t calls{};
};
std::array<ThreadTrace, 8> threadTraces{};
unsigned traceBudget = 32;

void traceUpdate(DWORD tid, Address instance, uint64_t calls, const char* reason)
{
    if (!traceBudget) {
        return;
    }
    --traceBudget;
    char fields[512];
    sprintf_s(fields,
              ",\"previous_tid\":%lu,\"actual_tid\":%lu,\"previous_tid_source\":\"%s\","
              "\"post_update_tid\":%lu,\"context\":\"after_original_update\","
              "\"instance_token\":\"%llx\",\"thread_calls\":%llu,\"contended_calls\":%llu,"
              "\"hook_call_overlaps\":%llu,\"discarded_captures\":%llu,"
              "\"reason\":\"%s\"",
              lastObservationThread, tid, activeInstance ? "previous_observation" : "unbound",
              installerThread, static_cast<unsigned long long>(instance),
              static_cast<unsigned long long>(calls),
              static_cast<unsigned long long>(observationGate.busy()),
              static_cast<unsigned long long>(observationGate.overlaps()),
              static_cast<unsigned long long>(discardedCaptures), reason);
    recordProbe("dice_hook_thread", fields);
}

uint64_t countUpdate(DWORD tid)
{
    for (auto& entry : threadTraces) {
        if (!entry.tid || entry.tid == tid) {
            entry.tid = tid;
            return ++entry.calls;
        }
    }
    return 0;
}
const char* phaseName(const Snapshot& snapshot)
{
    if (snapshot.playerTurn) {
        return "player_turn";
    }
    // C_Dice transition RVAs from AutoDice NOTES.md and the verified baseline.
    switch (snapshot.phaseRva) {
    case 0x3F71A00: return "rolling";
    case 0x3F716C0: return "passing";
    default: return "unknown";
    }
}

void emitSnapshot(const Snapshot& snapshot)
{
    std::ostringstream json;
    json.imbue(std::locale::classic());
    json << ",\"session\":" << session
         << ",\"phase\":\"" << phaseName(snapshot) << "\",\"phase_rva\":" << snapshot.phaseRva
         << ",\"input_state\":" << snapshot.input << ",\"active_player\":";
    if (snapshot.active < 0) {
        json << "null";
    } else {
        json << snapshot.active;
    }
    const bool ready = snapshot.playerTurn && snapshot.active == 0 && snapshot.input == 5;
    json << ",\"ready_to_select\":" << (ready ? "true" : "false")
         << ",\"target\":" << snapshot.target
         << ",\"scores\":[" << snapshot.score[0] << ',' << snapshot.score[1] << ']'
         << ",\"turn_points\":[" << snapshot.turn[0] << ',' << snapshot.turn[1] << ']';
    unsigned free = 0;
    unsigned held = 0;
    if (!snapshot.poolKnown) {
        json << ",\"dice\":null";
    } else {
        json << ",\"dice\":[";
        for (unsigned index = 0; index < snapshot.count; ++index) {
            const auto& die = snapshot.dice[index];
            if (index) {
                json << ',';
            }
            free += die.state == 0;
            held += die.state == 1;
            json << "{\"id\":" << die.id << ",\"face\":" << die.face << ",\"state\":"
                 << static_cast<unsigned>(die.state) << ",\"joker_side\":"
                 << (die.jokerSide ? "true" : "false") << ",\"side_weights\":";
            if (die.weights) {
                json << '[';
                for (unsigned side = 0; side < die.weights->size(); ++side) {
                    if (side) {
                        json << ',';
                    }
                    json << (*die.weights)[side];
                }
                json << ']';
            } else {
                json << "null";
            }
            json << '}';
        }
        json << ']';
    }
#ifdef DICE_ADVISOR_TRANSITIONS_V7
    json << ",\"transition_observation\":";
    if (const auto& source = snapshot.transitions) {
        json << "{\"dispatcher_entries\":" << (source->stamp >> 32)
             << ",\"overlapping_or_reentrant_entries\":" << source->overlaps
             << ",\"model_token\":\"" << std::hex << source->modelToken
             << "\",\"last_dispatch_model_token\":\"" << source->lastDispatchToken
             << std::dec << "\",\"last_dispatch_tid\":" << source->lastTid
             << ",\"native_roll_ordinal\":" << source->ordinal;
#ifdef DICE_ADVISOR_TRANSITIONS_V8
        const auto& completion = source->completion;
        json << ",\"same_thread_reentries\":" << completion.sameThread
             << ",\"cross_thread_roots\":" << completion.crossThread
             << ",\"owner_returns\":" << completion.completed
             << ",\"last_owner_return\":";
        if (!completion.completed || completion.modelToken != source->modelToken ||
            !completion.before || !completion.after) {
            json << "null";
        } else {
            json << "{\"tid\":" << completion.tid << ",\"before_phase_rva\":" << completion.before
                 << ",\"after_phase_rva\":" << completion.after << '}';
        }
#endif
        json << '}';
    } else {
        json << "null";
    }
#endif

    json << ",\"next_roll_count_if_selection_scores\":";
    if (!ready || !snapshot.poolKnown || !held || snapshot.count > 6) {
        json << "null";
    } else {
        json << (free ? free : snapshot.count);
    }
#ifdef DICE_ADVISOR_DIAGNOSTICS_1D
    json << ",\"revision\":" << baseRevision;
#endif
    recordProbe("dice_snapshot", json.str().c_str());
}

#ifdef DICE_ADVISOR_DIAGNOSTICS_1D
template<class T>
void field(std::ostream& json, const std::optional<T>& value, const char* source)
{
    json << "{\"status\":\"" << (value ? "observed" : "unknown") << "\",\"value\":";
    if (value) {
        json << std::boolalpha << *value << ",\"source\":\"" << source << '"';
    } else {
        json << "null,\"source\":null";
    }
    json << '}';
}

void emitDiagnostics(const dice::diagnostic::Sample& sample, uint64_t generation)
{
    constexpr auto unknown = "{\"status\":\"unknown\",\"value\":null,\"source\":null}";
    std::ostringstream json;
    json << ",\"session\":" << session << ",\"generation\":" << generation
         << ",\"base_revision\":" << baseRevision
         << ",\"diagnostic_revision\":" << diagnosticPublication.version() << ",\"badges\":[";
    for (unsigned side = 0; side < sample.badges.size(); ++side) {
        if (side) {
            json << ',';
        }
        const auto& badge = sample.badges[side];
        json << "{\"player_index\":" << side << ",\"equipped\":";
        field(json, badge.equipped, badge.emptyItemHandle ? "empty_typed_badge_item" : "player_badge_handle");
        json << ",\"type\":";
        field(json, badge.type, "badge_item_class");
        json << ",\"subtype\":";
        field(json, badge.subtype, "badge_item_class");
        json << ",\"raw_activation_counter\":";
        field(json, badge.rawCounter, "badge_gate_positive_operand");
        json << ",\"remaining_uses\":" << unknown << ",\"total_uses\":" << unknown
             << ",\"activation_available\":" << unknown << ",\"active_effects\":" << unknown
             << ",\"cancelled\":" << unknown << '}';
    }
    json << "],\"hud\":{\"selected_points\":" << unknown << ",\"all_selected_score\":" << unknown
         << ",\"can_score_and_continue\":" << unknown << ",\"can_score_and_pass\":" << unknown
         << ",\"model_can_score\":" << unknown << ",\"model_can_pass\":" << unknown
         << ",\"badge_action_available\":" << unknown
         << ",\"highlighted_die_id\":";
    if (sample.cursor.observed && !sample.cursor.id) {
        json << "{\"status\":\"observed\",\"value\":null,\"source\":\"visual_cursor_negative_index\"}";
    } else {
        field(json, sample.cursor.id, "visual_cursor_to_live_pool");
    }
    json << '}';
    recordProbe("dice_diagnostic_snapshot", json.str().c_str());
}

void observeDiagnostics(Address self, Address model, const Snapshot& snapshot,
                        bool baseChanged, const dice::ObservationGate::Call& call)
{
    const auto sample = sampleDiagnostics(self, model, snapshot);
    if (!diagnosticPublication.needsSample(baseChanged, sample)) {
        return;
    }
    dice::diagnostic::Sample accepted;
    Snapshot check{};
    Address checkModel{};
    try {
        if (captureChecked(self, check, &checkModel) == ReadResult::valid &&
            checkModel == model && check == snapshot &&
            sampleDiagnostics(self, model, check) == sample) {
            accepted = sample;
        }
    } catch (const UnreadableGameMemory&) {
        // An unstable optional observation is published as unknown.
    }
    if (call.current() && enabled.load(std::memory_order_acquire) &&
        diagnosticPublication.accept(session, call.resetGeneration(), observationGate.generation(),
                                     true, baseChanged, accepted)) {
        emitDiagnostics(accepted, call.resetGeneration());
    }
}
#endif
#ifdef DICE_ADVISOR_V10
#include "live_solver.inl"
#ifdef DICE_ADVISOR_V11
#include "native_hint.inl"
#endif
#endif
void finishSession(const char* reason)
{
#ifdef DICE_ADVISOR_V10
    invalidateSolver();
#endif
    if (activeInstance) {
        const auto fields = ",\"session\":" + std::to_string(session) + ",\"reason\":\"" + reason +
            "\",\"contended_calls\":" + std::to_string(observationGate.busy()) +
            ",\"hook_call_overlaps\":" + std::to_string(observationGate.overlaps()) +
            ",\"discarded_captures\":" + std::to_string(discardedCaptures);
        recordProbe("dice_session_end", fields.c_str());
    }
#ifdef DICE_ADVISOR_DIAGNOSTICS_1D
    diagnosticPublication.reset();
    baseRevision = 0;
#endif
    previous.reset();
    activeInstance.reset();
    lastObservationThread = 0;
}

void applyReset()
{
    const auto generation = observationGate.generation();
    if (generation != appliedReset) {
        finishSession("game_load");
        appliedReset = generation;
    }
}

void observe(void* self, DWORD tid, const dice::ObservationGate::Call& call)
{
#ifdef DICE_ADVISOR_ACTION_CONTEXT
    emitInventoryStopContext();
#ifdef DICE_ADVISOR_V10
    const auto ticket = inventoryFence.capture();
    bool accepted = false;
    struct Retire {
        bool& accepted;
        ~Retire() { if (!accepted) invalidateSolver(); }
    } retire{accepted};
    if (!ticket) return;
#endif
#endif
    applyReset();
    const auto instance = reinterpret_cast<Address>(self) ^ instanceSalt;
    const auto calls = countUpdate(tid);
    const bool sample = calls == 1 || calls == 16 || calls == 256 || calls == 4096;
    if (!call.current()) {
        if (sample) {
            traceUpdate(tid, instance, calls, "overlap_or_invalidation_before_copy");
        }
        return;
    }
    if (activeInstance && *activeInstance != instance) {
        if (sample) {
            traceUpdate(tid, instance, calls, "different_instance");
        }
        return;
    }

    Snapshot snapshot{};
    Address modelIdentity{};
    auto result = ReadResult::invalid;
    try {
        result = captureChecked(reinterpret_cast<Address>(self), snapshot, &modelIdentity);
    } catch (const UnreadableGameMemory&) {
        // A failed OS-mediated copy is treated like an invalid layout.
    }
#ifdef DICE_ADVISOR_TRANSITIONS_V7
    if (snapshot.transitions && snapshot.transitions->stamp != dispatchStamp.load()) {
        ++discardedCaptures;
        return;
    }
#endif

    if (!call.current() || !enabled.load(std::memory_order_acquire)) {
        ++discardedCaptures;
        if (sample || discardedCaptures == 1) {
            traceUpdate(tid, instance, calls, "overlap_or_invalidation_during_copy");
        }
        return;
    }
    if (result != ReadResult::valid) {
        if (result == ReadResult::invalid && activeInstance) {
            traceUpdate(tid, instance, calls, "invalid_active_layout");
            enabled.store(false, std::memory_order_release);
            finishSession("invalid_layout");
            recordProbe("dice_observation_disabled_invalid_layout");
        } else if (sample) {
            traceUpdate(tid, instance, calls, result == ReadResult::absent ?
                        "model_or_players_not_ready" : "unvalidated_layout");
        }
        return;
    }
    const bool ready = snapshot.playerTurn && snapshot.active == 0 && snapshot.input == 5 &&
                       snapshot.poolKnown && snapshot.count;
    if ((activeInstance || ready) && previous != snapshot) {
        Snapshot verification{};
        auto verificationResult = ReadResult::invalid;
        try {
            verificationResult = captureChecked(reinterpret_cast<Address>(self), verification);
        } catch (const UnreadableGameMemory&) {
        }
        if (!call.current() || verificationResult != ReadResult::valid || verification != snapshot) {
            ++discardedCaptures;
            if (sample || discardedCaptures == 1) {
                traceUpdate(tid, instance, calls, "copy_not_stable");
            }
            return;
        }
    }
    if (!activeInstance) {
        if (!ready) {
            if (sample) {
                traceUpdate(tid, instance, calls, "waiting_for_ready_player_turn");
            }
            return;
        }
        activeInstance = instance;
        traceUpdate(tid, instance, calls, "observation_session_bound");
        ++session;
        const auto fields = ",\"session\":" + std::to_string(session);
        recordProbe("dice_session_start", fields.c_str());
    } else if (sample || (lastObservationThread != tid && previous != snapshot)) {
        traceUpdate(tid, instance, calls, lastObservationThread != tid ?
                    "sequential_thread_migration" : "observation_thread_sample");
    }
    lastObservationThread = tid;
    lastUpdate = GetTickCount64();
    const bool baseChanged = previous != snapshot;
    if (baseChanged && call.current() && enabled.load(std::memory_order_acquire)) {
        // The copy is independent of the game at this point. PostUpdate cannot
        // close the session until this lease is released.
        previous = snapshot;
#ifdef DICE_ADVISOR_DIAGNOSTICS_1D
        ++baseRevision;
#endif
        emitSnapshot(snapshot);
    }
#ifdef DICE_ADVISOR_DIAGNOSTICS_1D
#ifdef DICE_ADVISOR_V10
    if (ready && previous == snapshot && diagnosticPublicationEnabled) {
        try {
            accepted = advise(reinterpret_cast<Address>(self), modelIdentity, snapshot, call, *ticket);
        } catch (...) {
            recordProbe("solver_error");
        }
    }
#endif
    if (diagnosticPublicationEnabled && call.current() && enabled.load(std::memory_order_acquire)) {
        try {
            observeDiagnostics(reinterpret_cast<Address>(self), modelIdentity, snapshot, baseChanged, call);
        } catch (...) {
            diagnosticPublicationEnabled = false;
            recordProbe("diagnostic_publication_disabled");
        }
    }
#endif
}

void updateHook(void* self, float dt)
{
#ifdef DICE_ADVISOR_ACTION_CONTEXT
    struct UpdateContext {
        const bool previous = insideDiceUpdate;
        UpdateContext() { insideDiceUpdate = true; }
        ~UpdateContext() { insideDiceUpdate = previous; }
    } context;
#endif
    const dice::ObservationGate::Call call(observationGate);
    originalUpdate.load(std::memory_order_acquire)(self, dt);
    if (!enabled.load(std::memory_order_acquire)) {
        return;
    }
    try {
        const dice::ObservationGate::Lease lease(observationGate);
        if (!lease) {
            observationGate.countBusyObservation();
            return;
        }
        if (enabled.load(std::memory_order_relaxed)) {
            observe(self, GetCurrentThreadId(), call);
        }
    } catch (...) {
        enabled.store(false, std::memory_order_release);
        recordProbe("dice_observation_disabled_exception");
    }
}
} // namespace

bool dice::autoDicePresent() noexcept
{
    return GetModuleHandleW(L"kcd2_autodice.dll") != nullptr;
}

bool dice::resolve(HMODULE game)
{
    layout.base = reinterpret_cast<Address>(game);
    const auto dos = read<IMAGE_DOS_HEADER>(layout.base);
    const auto* pe = reinterpret_cast<const IMAGE_NT_HEADERS64*>(layout.base + dos.e_lfanew);
    const auto* headers = IMAGE_FIRST_SECTION(pe);
    auto& data = layout.data;
    for (unsigned index = 0; index < pe->FileHeader.NumberOfSections; ++index) {
        const auto& header = headers[index];
        const Section section{layout.base + header.VirtualAddress,
                              layout.base + header.VirtualAddress + header.Misc.VirtualSize};
        if (std::memcmp(header.Name, ".text\0\0\0", 8) == 0) {
            layout.text = section;
        } else if ((header.Characteristics & IMAGE_SCN_MEM_READ) &&
                   !(header.Characteristics & (IMAGE_SCN_MEM_DISCARDABLE | IMAGE_SCN_MEM_EXECUTE))) {
            data.push_back(section);
        }
    }

#ifdef DICE_ADVISOR_DIAGNOSTICS_1D
    try {
        resolveDiagnostics();
    } catch (...) {
        diagnosticLayout = {};
    }
#endif
    layout.update = uniquePattern(layout.text, SIG_UPDATE);
    const auto gate = uniquePattern(layout.text, SIG_GATE);
    for (const auto* pattern : {SIG_GETMODEL, SIG_CURPM, SIG_COLLECT, SIG_TURNPTS,
                                SIG_TOTAL, SIG_PLAYERS, SIG_TARGET, SIG_WEIGHTS}) {
        if (!uniquePattern(layout.text, pattern)) {
            return false;
        }
    }
    layout.table = uniqueVtable(layout.base, data, ".?AVC_Dice@playermodule@wh@@");
    layout.model = uniqueVtable(layout.base, data, ".?AVC_DiceGameModel@playermodule@wh@@");
    layout.player = uniqueVtable(layout.base, data, ".?AVC_DiceGamePlayerModel@playermodule@wh@@");
    layout.die = uniqueVtable(layout.base, data, ".?AVC_DieModel@playermodule@wh@@");
    layout.playerTurn = uniqueVtable(layout.base, data, ".?AVC_PlayerTurnDiceGameState@playermodule@wh@@");
#ifdef DICE_ADVISOR_ACTION_CONTEXT
#ifdef DICE_ADVISOR_V10
#ifdef DICE_ADVISOR_V11
    hintSignatures = uniquePattern(layout.text,
        "48 8B 0D 3A EF 83 02 48 8B 01 FF 90 38 06 00 00") == layout.base + 0x20EE9C7 &&
        uniquePattern(layout.text,
        "4C 8B DC 48 83 EC 48 49 8D 43 40 49 89 43 F0 49 8B 43 38") == layout.base + 0x374DBA0;
#endif
    startupTable = uniqueVtable(layout.base, data, ".?AVC_GameStartup@game@wh@@");
    if (startupTable != layout.base + 0x3D18750 ||
        read<Address>(startupTable + 24) != layout.base + 0x39E4058 ||
        uniquePattern(layout.text, "40 53 48 83 EC 20 48 8B D9 B1 01 E8 DC 02 5E FD") != layout.base + 0x39E4058)
        return false;
#endif
    layout.inventoryAction = uniqueVtable(layout.base, data,
        ".?AVC_OpenInventoryDiceAction@playermodule@wh@@", 0x10);
    const auto inventoryStop = uniquePattern(layout.text,
        "40 53 48 83 EC 20 48 8D 59 F0 C6 41 18 00 83 FA 01 C6 43 29 01 48 8B D3 0F 94 C0 88 41 1A 48 83 C1 08 E8 35 D1 51 FD");
    if (layout.inventoryAction == layout.base + 0x473F4D0 &&
        inventoryStop == layout.base + 0x2E880F0 &&
        read<Address>(layout.inventoryAction + 2 * sizeof(Address)) == inventoryStop) {
        layout.inventoryStop = inventoryStop;
    }
#endif
#ifdef DICE_ADVISOR_TRANSITIONS_V7
    const auto dispatcher = uniquePattern(layout.text,
        "48 8B C4 48 89 58 08 48 89 68 10 48 89 70 18 48 89 78 20 41 54 41 56 41 57 48 83 EC 30 80 B9 0C 01 00 00 00");
    layout.delegate = uniqueVtable(layout.base, data, ".?AVC_DiceGameModel@playermodule@wh@@", 0x18);
    // Verify the exact table/implementation pair and the reader and writer of the ordinal.
    if (layout.delegate == layout.base + 0x473F368 && dispatcher == layout.base + 0x2E953C8 &&
        read<Address>(layout.delegate + dispatchSlot * sizeof(Address)) == dispatcher &&
        read<Address>(layout.delegate + 16 * sizeof(Address)) == layout.base + 0x1A7EC00 &&
        read<Address>(layout.delegate + 17 * sizeof(Address)) == layout.base + 0x1A9AB10 &&
        std::memcmp(reinterpret_cast<const void*>(layout.base + 0x1A7EC00),
                    "\x8b\x81\x04\x01\x00\x00\xc3", 7) == 0 &&
        std::memcmp(reinterpret_cast<const void*>(layout.base + 0x1A9AB10),
                    "\x89\x91\x04\x01\x00\x00\xc3", 7) == 0) {
        layout.dispatch = dispatcher;
    }
#endif

    return layout.update && gate && layout.table && layout.model && layout.player && layout.die &&
           layout.playerTurn && std::any_of(data.begin(), data.end(), [](const Section& section) {
               return section.contains(layout.table, (gateSlot + 1) * sizeof(Address));
           }) && read<Address>(layout.table + gateSlot * sizeof(Address)) == gate;
}

#ifdef DICE_ADVISOR_DIAGNOSTICS_1D
unsigned dice::diagnosticSources() noexcept
{
    const auto base = (diagnosticLayout.badge ? 1u : 0u) | (diagnosticLayout.counter ? 2u : 0u) |
                      (diagnosticLayout.cursor ? 4u : 0u);
#ifdef DICE_ADVISOR_DIAGNOSTICS_1D_V6
    return base | (diagnosticLayout.emptyItemSentinels ? 8u : 0u);
#else
    return base;
#endif
}
#endif

#ifdef DICE_ADVISOR_TRANSITIONS_V7
bool dice::transitionSource() noexcept
{
    return layout.dispatch && read<Address>(layout.delegate + dispatchSlot * sizeof(Address)) == layout.dispatch;
}

static bool installDispatchObserver() noexcept
{
    if (!dice::transitionSource()) {
        return false;
    }
    dispatchSalt = instanceSalt;
    originalDispatch.store(reinterpret_cast<Dispatch>(layout.dispatch), std::memory_order_release);
    auto* slot = reinterpret_cast<void* volatile*>(layout.delegate + dispatchSlot * sizeof(Address));
    DWORD previousProtection{};
    if (!VirtualProtect(const_cast<void**>(slot), sizeof(void*), PAGE_READWRITE, &previousProtection)) {
        return false;
    }
    auto* const original = reinterpret_cast<void*>(layout.dispatch);
    auto* const observer = reinterpret_cast<void*>(&dispatchHook);
    const bool installed = InterlockedCompareExchangePointer(slot, observer, original) == original;
    DWORD ignored{};
    if (!VirtualProtect(const_cast<void**>(slot), sizeof(void*), previousProtection, &ignored)) {
        if (installed) {
            InterlockedCompareExchangePointer(slot, original, observer);
            VirtualProtect(const_cast<void**>(slot), sizeof(void*), previousProtection, &ignored);
        }
        return false;
    }
    return installed;
}
#endif

#ifdef DICE_ADVISOR_TRANSITIONS_TEST
bool dice::testDispatcherAccounting()
{
    struct Task {
        std::latch& entered;
        std::latch& released;
    };
    originalDispatch.store(+[](void* delegate, void* request) {
        if (request) {
            auto& task = *static_cast<Task*>(request);
            dispatchHook(delegate, nullptr);
            task.entered.count_down();
            task.released.wait();
        }
    });
    std::latch entered(1), released(1);
    Task task{entered, released};
    std::thread first([&] { dispatchHook(nullptr, &task); });
    entered.wait();
    dispatchHook(nullptr, nullptr);
    released.count_down();
    first.join();
    const auto completion = loadDispatchCompletion();
#ifdef DICE_ADVISOR_V10
#ifdef DICE_ADVISOR_V11
    if (!hintSignatures) return false;
#endif
    if (!testAdvice()) return false;
#endif
    return completion.sameThread == 1 && completion.crossThread == 1 && completion.completed == 1 &&
           !completion.before && !completion.after && (dispatchStamp.load() >> 32) == 3 &&
           static_cast<uint32_t>(dispatchStamp.load()) == 0;
}
#endif

#ifdef DICE_ADVISOR_ACTION_CONTEXT
bool dice::inventoryStopSource() noexcept
{
    return layout.inventoryStop &&
           read<Address>(layout.inventoryAction + 2 * sizeof(Address)) == layout.inventoryStop;
}
#endif

bool dice::originalSlot() noexcept
{
    return layout.table && read<Address>(layout.table + updateSlot * sizeof(Address)) == layout.update;
}

bool dice::start() noexcept
{
    if (autoDicePresent()) {
        recordProbe("dice_hook_skipped_autodice_loaded");
        return false;
    }
    auto* slot = reinterpret_cast<void* volatile*>(layout.table + updateSlot * sizeof(Address));
    if (!originalSlot()) {
        recordProbe("dice_hook_skipped_slot_changed");
        return false;
    }
    HMODULE pinned = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            reinterpret_cast<LPCWSTR>(&updateHook), &pinned)) {
        recordProbe("dice_hook_skipped_module_pin_failed");
        return false;
    }
    installerThread = GetCurrentThreadId();
    LARGE_INTEGER counter{};
    QueryPerformanceCounter(&counter);
    instanceSalt = static_cast<Address>(counter.QuadPart) ^ reinterpret_cast<Address>(&instanceSalt);
    originalUpdate.store(reinterpret_cast<Update>(layout.update), std::memory_order_release);
    DWORD protection = 0;
    if (!VirtualProtect(const_cast<void**>(slot), sizeof(void*), PAGE_READWRITE, &protection)) {
        recordProbe("dice_hook_skipped_protection_failed");
        return false;
    }
    auto* expected = reinterpret_cast<void*>(layout.update);
    const auto installed = InterlockedCompareExchangePointer(slot, reinterpret_cast<void*>(&updateHook),
                                                               expected) == expected;
    DWORD ignored = 0;
    const bool restored = VirtualProtect(const_cast<void**>(slot), sizeof(void*), protection, &ignored);
    if (installed && !restored) {
        InterlockedCompareExchangePointer(slot, expected, reinterpret_cast<void*>(&updateHook));
        VirtualProtect(const_cast<void**>(slot), sizeof(void*), protection, &ignored);
    }
    const bool observing = installed && restored;
    enabled.store(observing, std::memory_order_release);
    recordProbe(!restored ? "dice_hook_protection_restore_failed" :
                observing ? "dice_hook_installed" : "dice_hook_skipped_slot_changed");
#ifdef DICE_ADVISOR_DIAGNOSTICS_1D
    recordProbe(diagnosticLayout.badge ? "diagnostic_badge_source_resolved" : "diagnostic_badge_source_unresolved");
    recordProbe(diagnosticLayout.counter ? "diagnostic_counter_source_resolved" : "diagnostic_counter_source_unresolved");
    recordProbe(diagnosticLayout.cursor ? "diagnostic_cursor_source_resolved" : "diagnostic_cursor_source_unresolved");
#ifdef DICE_ADVISOR_DIAGNOSTICS_1D_V6
    recordProbe(diagnosticLayout.emptyItemSentinels ? "diagnostic_badge_absence_source_resolved" :
                                                     "diagnostic_badge_absence_source_unresolved");
#endif
#endif
#ifdef DICE_ADVISOR_TRANSITIONS_V7
    const bool dispatchReady = observing && installDispatchObserver();
    dispatchInstalled.store(dispatchReady, std::memory_order_release);
    recordProbe(dispatchReady ? "dice_transition_source_installed" : "dice_transition_source_unavailable");
#endif
#ifdef DICE_ADVISOR_ACTION_CONTEXT
    const bool stopReady = observing && installInventoryStopObserver();
#ifdef DICE_ADVISOR_V10
    recordProbe(stopReady && dispatchReady && startSolver() ? "solver_started" : "solver_unavailable");
#ifdef DICE_ADVISOR_V11
    recordProbe(hintSignatures ? "advisor_ui_resolved" : "advisor_ui_unavailable");
#endif
#endif
    recordProbe(stopReady ? "dice_inventory_stop_source_installed" :
                                                            "dice_inventory_stop_source_unavailable");
#endif
    return observing;
}

bool dice::endFrame() noexcept
{
    try {
        const dice::ObservationGate::Lease lease(observationGate);
        if (lease) {
            applyReset();
            if (activeInstance && GetTickCount64() - lastUpdate >= 2000) {
                finishSession("updates_stopped");
            }
#ifdef DICE_ADVISOR_V11
            drawAdvisorFrame();
#endif
        }
    } catch (...) {
        enabled.store(false, std::memory_order_release);
        recordProbe("dice_observation_disabled_exception");
    }
    return enabled.load(std::memory_order_acquire);
}

void dice::stopMonitoring() noexcept
{
    enabled.store(false, std::memory_order_release);
}

void dice::reset() noexcept
{
    observationGate.invalidate();
#ifdef DICE_ADVISOR_V10
    inventoryFence.invalidate();
    invalidateSolver();
#endif
}
