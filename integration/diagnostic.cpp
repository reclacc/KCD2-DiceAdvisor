// SPDX-License-Identifier: GPL-3.0-only
#include "diagnostic.h"

#include <algorithm>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string_view>

namespace kcd2::integration {
namespace {
constexpr std::string_view events[]{"solver_request", "solver_result", "solver_cancelled",
    "solver_result_discarded", "solver_incomplete", "solver_unsupported", "solver_error"};
constexpr std::string_view reasons[]{"none", "no_ready_roll", "unknown_effects", "unsupported_effects",
    "invalid_dice", "invalid_score", "unsupported_joker", "superseded", "user_cancelled",
    "work_budget", "cache_limit", "failed"};
constexpr std::string_view actions[]{"bust", "bank", "roll", "warlord_bank", "double_bank",
    "double_roll", "extra_roll", "resurrect", "transmute", "badge_reroll"};

void actionJson(std::ostream& out, const GameSnapshot& snapshot, const solver::Action& action)
{
    out << "{\"action\":\"" << actions[static_cast<unsigned>(action.kind)] << "\",\"dice\":[";
    bool first = true;
    for (const int id : action.ids) {
        const auto die = std::ranges::find(snapshot.math.dice, id, &GameDie::id);
        if (!first) {
            out << ',';
        }
        first = false;
        out << "{\"id\":" << id << ",\"face\":";
        if (die != snapshot.math.dice.end() && die->face) {
            out << *die->face;
        } else {
            out << "null";
        }
        out << '}';
    }
    out << "],\"combination_points\":";
    if ((action.kind == solver::ActionKind::bank || action.kind == solver::ActionKind::roll) &&
        snapshot.math.turn && action.points) {
        out << *action.points - *snapshot.math.turn;
    } else {
        out << "null";
    }
    out << ",\"bust_probability\":";
    if (action.kind == solver::ActionKind::roll && action.bust) {
        out << *action.bust;
    } else {
        out << "null";
    }
    out << ",\"evaluation\":" << action.value << ",\"next_dice\":" << action.nextDice
        << ",\"hot_dice\":" << (action.hotDice ? "true" : "false")
        << ",\"native_action_available\":null}";
}
} // namespace

DiagnosticEvent terminalEvent(const Result& result) noexcept
{
    if (result.reason == Reason::failed) {
        return DiagnosticEvent::error;
    }
    switch (result.status) {
    case Status::incomplete: return DiagnosticEvent::incomplete;
    case Status::unsupported: return DiagnosticEvent::unsupported;
    case Status::calculating: return DiagnosticEvent::request;
    case Status::cancelled: return DiagnosticEvent::cancelled;
    case Status::ready: return DiagnosticEvent::result;
    }
    return DiagnosticEvent::error;
}

void writeDiagnostic(std::ostream& out, DiagnosticEvent event, const GameSnapshot& snapshot,
                     const Settings& settings, const Result* result, Counters counters)
{
    if ((result && result->key != snapshot.key) ||
        (event == DiagnosticEvent::result && (!result || result->status != Status::ready ||
                                              result->actions.empty() || result->metric != settings.mode))) {
        throw std::invalid_argument("diagnostic input and result do not agree");
    }
    std::ostringstream json;
    json.imbue(std::locale::classic());
    json << std::setprecision(17);
    const auto& key = snapshot.key;
    json << "{\"event\":\"" << events[static_cast<unsigned>(event)]
         << "\",\"key\":{\"process_instance_id\":\"" << std::hex << std::setfill('0')
         << std::setw(16) << key.process[0] << std::setw(16) << key.process[1] << std::dec
         << "\",\"game_id\":" << key.game << ",\"turn_epoch\":" << key.turn << ",\"roll_id\":" << key.roll
         << ",\"math_revision\":" << key.math << "},\"mode\":\""
         << (settings.mode == solver::Mode::race ? "race" : "finish")
         << "\",\"depth\":" << settings.depth;
    if (result) {
        json << ",\"reason\":\"" << reasons[static_cast<unsigned>(result->reason)]
             << "\",\"elapsed_ms\":" << result->elapsedMs
             << ",\"cache_entries\":" << result->stats.cacheEntries
             << ",\"estimated_cache_bytes\":" << result->stats.estimatedCacheBytes
             << ",\"work\":" << result->stats.work << ",\"cache_hits\":" << result->stats.cacheHits;
    }
    json << ",\"queued\":" << counters.queued << ",\"started\":" << counters.started
         << ",\"replaced\":" << counters.replaced << ",\"discarded\":" << counters.discarded
         << ",\"last_stop_to_discard_ms\":";
    if (counters.lastStopToDiscardMs) {
        json << *counters.lastStopToDiscardMs;
    } else {
        json << "null";
    }
    if (event == DiagnosticEvent::result) {
        json << ",\"metric\":\"" << (settings.mode == solver::Mode::race
            ? "race_utility" : "reach_target_this_turn_probability") << "\",\"recommendation\":";
        actionJson(json, snapshot, result->actions.front());
        json << ",\"alternatives\":[";
        for (std::size_t i = 1; i < std::min<std::size_t>(result->actions.size(), 4); ++i) {
            if (i != 1) {
                json << ',';
            }
            actionJson(json, snapshot, result->actions[i]);
        }
        json << ']';
    }
    json << "}\n";
    out << json.str();
}

} // namespace kcd2::integration
