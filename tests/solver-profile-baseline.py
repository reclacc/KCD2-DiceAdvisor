"""Instrument a disposable copy of the pre-optimization solver for attribution."""
import argparse
from pathlib import Path
import shutil

p = argparse.ArgumentParser(description=__doc__)
p.add_argument("baseline_source", type=Path)
p.add_argument("destination", type=Path)
a = p.parse_args()
a.destination.mkdir(parents=True, exist_ok=True)
for name in ("solver.h", "CMakeLists.txt", "cli.cpp"):
    shutil.copyfile(a.baseline_source / name, a.destination / name)
source = (a.baseline_source / "solver.cpp").read_text()
support = r"""
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <new>
namespace {
using ProfileClock = std::chrono::steady_clock;
struct Bucket { uint64_t count{}, nanos{}, samples{}; };
enum Stage { key, lookup, scoreMiss, holdMiss, outcomeMiss, futureMiss, valueMiss, reroll, stages };
const char* names[] = {"key", "lookup", "score_miss", "hold_miss", "outcome_miss",
                       "future_miss", "value_miss", "badge_branch"};
thread_local Bucket timing[stages];
thread_local uint64_t allocations{}, allocationBytes{}, allocationNs{}, allocationsTimed{};
thread_local uint64_t hits[6]{}, misses[6]{};
thread_local uint64_t holdsEnumerated{}, outcomesEnumerated{}, badgeOutcomes{};
struct Sample {
    Bucket& stat;
    bool timed;
    ProfileClock::time_point started;
    explicit Sample(Stage stage) : stat(timing[stage]), timed((stat.count++ & 127) == 0) {
        if (timed) started = ProfileClock::now();
    }
    ~Sample() {
        if (timed) {
            stat.nanos += std::chrono::duration_cast<std::chrono::nanoseconds>(ProfileClock::now()-started).count();
            ++stat.samples;
        }
    }
};
}
void* operator new(std::size_t n) {
    bool time = (allocations++ & 127) == 0;
    allocationBytes += n;
    auto start = time ? ProfileClock::now() : ProfileClock::time_point{};
    auto ptr = std::malloc(n ? n : 1);
    if (time) {
        allocationNs += std::chrono::duration_cast<std::chrono::nanoseconds>(ProfileClock::now()-start).count();
        ++allocationsTimed;
    }
    if (!ptr) throw std::bad_alloc();
    return ptr;
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
"""
source = source.replace("namespace kcd2::solver {", support + "\nnamespace kcd2::solver {", 1)
for i, (table, key, stage) in enumerate((
        ("scores", "histogram", "scoreMiss"), ("kept", "roll", "holdMiss"),
        ("chances", "pool", "outcomeMiss"), ("busts", "pool", None),
        ("futures", "key", "futureMiss"), ("values", "key", "valueMiss"))):
    target = f"if (auto at = {table}.find({key}); at != {table}.end()) {{"
    assert source.count(target) == 1
    source = source.replace(target, f"""auto at = [&] {{ Sample t(lookup); return {table}.find({key}); }}();
        if (at != {table}.end()) {{
            ++hits[{i}];""")
    start = source.index(f"++hits[{i}];")
    end = source.index("\n        }", start) + len("\n        }")
    source = source[:end] + f"\n        ++misses[{i}];" + (
        f"\n        Sample measuring({stage});" if stage else ""
    ) + source[end:]
for old in ("auto key = std::tuple{pool, points, charges, depth};",
            "auto key = std::tuple{roll, points, charges, depth};"):
    source = source.replace(old, old.replace("std::tuple{", "[&]{ Sample t(::key); return std::tuple{").replace("};", "}; }();"))
source = source.replace("            Histogram faces{};", "            ++holdsEnumerated;\n            Histogram faces{};")
source = source.replace("                Roll next = roll;", "                ++outcomesEnumerated;\n                Roll next = roll;")
source = source.replace("            unsigned high = rules.badge", "            Sample measureBadge(reroll);\n            unsigned high = rules.badge")
source = source.replace("                    Roll edited = keep;", "                    ++badgeOutcomes;\n                    Roll edited = keep;")
source = source.replace("Solver::~Solver() = default;", r"""Solver::~Solver()
{
    if (!impl) return;
    const char* tables[] = {"scores", "holds", "outcomes", "busts", "futures", "values"};
    const std::size_t count[] = {impl->scores.size(), impl->kept.size(), impl->chances.size(),
                                impl->busts.size(), impl->futures.size(), impl->values.size()};
    std::size_t nestedHolds{}, nestedChances{}, valueKeys{}, futureKeys{};
    for (const auto& [roll, options] : impl->kept) {
        nestedHolds += roll.capacity() * sizeof(Roll::value_type) + options.capacity() * sizeof(Kept);
        for (const auto& h : options) nestedHolds += h.remaining.capacity() * sizeof(Profile);
    }
    for (const auto& [pool, distribution] : impl->chances) {
        nestedChances += pool.capacity() * sizeof(Profile) + distribution.capacity() * sizeof(Chance);
        for (const auto& c : distribution) nestedChances += c.roll.capacity() * sizeof(Roll::value_type);
    }
    for (const auto& [key, val] : impl->values) valueKeys += std::get<0>(key).capacity() * sizeof(Roll::value_type);
    for (const auto& [key, val] : impl->futures) futureKeys += std::get<0>(key).capacity() * sizeof(Profile);
    std::size_t bustKeys{};
    for (const auto& [pool, val] : impl->busts) bustKeys += pool.capacity() * sizeof(Profile);
    const std::size_t nested[] = {0, nestedHolds, nestedChances, bustKeys, futureKeys, valueKeys};
    const std::size_t payload[] = {sizeof(decltype(impl->scores)::value_type), sizeof(decltype(impl->kept)::value_type),
        sizeof(decltype(impl->chances)::value_type), sizeof(decltype(impl->busts)::value_type),
        sizeof(decltype(impl->futures)::value_type), sizeof(decltype(impl->values)::value_type)};
    for (int i=0;i<6;++i) {
        std::fprintf(stderr,"%s entries=%zu hits=%llu misses=%llu estimated_bytes=%zu\n",tables[i],count[i],
                     hits[i],misses[i],nested[i]+count[i]*(payload[i]+32));
    }
    for (int i=0;i<stages;++i) {
        const auto& t=timing[i];
        std::fprintf(stderr,"%s calls=%llu samples=%llu estimated_ms=%.3f\n",names[i],t.count,t.samples,
                     t.samples ? double(t.nanos)/t.samples*t.count/1e6 : 0);
    }
    std::fprintf(stderr,"allocations=%llu requested_bytes=%llu sampled_alloc_ms=%.3f "
                 "hold_candidates=%llu outcome_edges=%llu badge_outcome_edges=%llu\n",
                 allocations,allocationBytes,allocationsTimed ? double(allocationNs)/allocationsTimed*allocations/1e6 : 0,
                 holdsEnumerated,outcomesEnumerated,badgeOutcomes);
}""")
(a.destination / "solver.cpp").write_text(source)
