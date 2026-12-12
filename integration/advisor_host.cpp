// SPDX-License-Identifier: GPL-3.0-only
#include "diagnostic.h"

#include <iostream>
#include <sstream>
#include <string>

using namespace kcd2::integration;

template<class T>
T read(std::istream& line)
{
    T value{};
    if (!(line >> value)) throw std::invalid_argument("invalid advisor command");
    return value;
}

int main()
{
    try {
        const auto process = newProcessId();
        Settings settings;
        settings.workBudget = 10'000'000;
        Worker worker(process, settings);
        std::optional<GameSnapshot> current;
        std::uint64_t revision = 0;
        std::cout << "{}" << std::endl;
        for (std::string input; std::getline(std::cin, input);) {
            std::istringstream line(input);
            const auto operation = read<std::string>(line);
            if (operation == "submit") {
                const auto game = read<std::uint64_t>(line);
                MathState state{.ready = true, .effects = Effects::none, .target = read<kcd2::solver::Points>(line),
                                .player = read<kcd2::solver::Points>(line), .opponent = read<kcd2::solver::Points>(line),
                                .turn = read<kcd2::solver::Points>(line)};
                for (auto& die : state.dice) {
                    die.id = read<int>(line);
                    die.face = read<int>(line);
                    die.state = static_cast<DieState>(read<int>(line));
                    auto& weights = die.weights.emplace();
                    for (auto& weight : weights) weight = read<double>(line);
                }
                // Synthetic nonzero turn/roll meet the offline adapter gate.
                // The consumer replaces this key with the source snapshot identity.
                current.emplace(Key{process, game, 1, 1, ++revision}, state, 0, std::nullopt);
                worker.submit(*current);
                std::cout << "{\"revision\":" << revision << "}\n";
            } else if (operation == "clear") {
                const auto game = read<std::uint64_t>(line);
                worker.submit(GameSnapshot{{process, game, 0, 0, ++revision}, {}, 0, {}});
                current.reset();
                std::cout << "{}\n";
            } else if (operation == "poll") {
                const auto value = worker.latest();
                if (current && value.key == current->key && value.status != Status::calculating) {
                    writeDiagnostic(std::cout, terminalEvent(value), *current, settings, &value, worker.counters());
                    current.reset();
                } else {
                    std::cout << "{}\n";
                }
            } else {
                throw std::invalid_argument("unknown advisor command");
            }
            std::cout << std::flush;
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
