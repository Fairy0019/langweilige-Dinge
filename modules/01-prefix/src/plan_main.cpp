#include "prefix/level.hpp"
#include "prefix/operations.hpp"
#include "prefix/vlsm.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace {

struct PlanState {
    const prefix::Level& level;
    std::vector<std::optional<prefix::IpPrefix>> chosen;

    explicit PlanState(const prefix::Level& level_ref)
        : level(level_ref), chosen(level_ref.requests.size()) {}

    [[nodiscard]] std::vector<prefix::Allocation> allocations() const {
        std::vector<prefix::Allocation> result;
        for (std::size_t i = 0; i < level.requests.size(); ++i) {
            if (chosen[i].has_value()) {
                result.push_back(prefix::Allocation{level.requests[i].name, *chosen[i]});
            }
        }
        return result;
    }
};

int find_request(const prefix::Level& level, const std::string& name) {
    for (std::size_t i = 0; i < level.requests.size(); ++i) {
        if (level.requests[i].name == name) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void print_help() {
    std::cout << "Commands:\n"
              << "  list                  show level and current allocations\n"
              << "  alloc <subnet> <cidr> allocate a prefix, e.g. alloc hq 192.168.0.0/24\n"
              << "  unalloc <subnet>      remove an allocation\n"
              << "  auto                  let the VLSM solver fill an optimal plan\n"
              << "  tree                  draw allocated prefixes as a binary prefix tree\n"
              << "  run                   run the operations simulation (if the level has one)\n"
              << "  submit                validate, score and run operations if configured\n"
              << "  reset                 clear all allocations\n"
              << "  help                  show this help\n"
              << "  quit                  exit\n";
}

void print_operations_summary(const prefix::Level& level) {
    const prefix::OperationsConfig& ops = level.operations;
    if (!ops.enabled) {
        return;
    }
    std::cout << "\nOperations: " << ops.routers.size() << " routers, " << ops.router_links.size()
              << " router links, " << ops.attachments.size() << " attachments, " << ops.flows.size()
              << " flows, routing=" << prefix::routing_protocol_name(ops.routing_protocol) << ", ";
    if (ops.arrival_model == prefix::ArrivalModel::Poisson) {
        std::cout << "rate=" << ops.rate_pps << " pps";
    } else {
        std::cout << "arrivals=mmpp(" << ops.mmpp.low_rate_pps << ".." << ops.mmpp.high_rate_pps
                  << " pps)";
    }
    std::cout << ", target p95=" << ops.target_p95_ms << " ms, packets=" << ops.default_packets
              << ", seed=" << ops.default_seed << "\n";
}

void print_table(const PlanState& state) {
    const prefix::Level& level = state.level;
    std::cout << "Level: " << level.name << "    Base: " << prefix::format_prefix(level.base_block)
              << " (" << prefix::prefix_size(level.base_block) << " addresses)\n\n";

    std::cout << std::left << std::setw(4) << "#" << std::setw(14) << "Subnet" << std::right
              << std::setw(6) << "Need" << "  " << std::left << std::setw(20) << "Allocated"
              << std::right << std::setw(7) << "Usable" << std::setw(7) << "Addrs" << std::setw(7)
              << "Waste" << "  " << std::left << "Status" << "\n";

    for (std::size_t i = 0; i < level.requests.size(); ++i) {
        const prefix::SubnetRequest& request = level.requests[i];
        std::cout << std::left << std::setw(4) << (i + 1) << std::setw(14) << request.name
                  << std::right << std::setw(6) << request.required_hosts << "  ";

        if (!state.chosen[i].has_value()) {
            std::cout << std::left << std::setw(20) << "-" << std::right << std::setw(7) << "-"
                      << std::setw(7) << "-" << std::setw(7) << "-"
                      << "  " << std::left << "missing" << "\n";
            continue;
        }

        const prefix::IpPrefix& chosen = *state.chosen[i];
        const std::uint64_t usable = prefix::usable_hosts(chosen);
        const std::uint64_t addresses = prefix::prefix_size(chosen);
        const std::uint64_t waste = addresses >= request.required_hosts
                                        ? addresses - request.required_hosts
                                        : 0;

        std::string status = "ok";
        if (!prefix::prefix_contains(level.base_block, chosen)) {
            status = "outside base";
        } else if (usable < request.required_hosts) {
            status = "too small";
        } else {
            for (std::size_t j = 0; j < level.requests.size(); ++j) {
                if (j == i || !state.chosen[j].has_value()) {
                    continue;
                }
                const prefix::IpPrefix& other = *state.chosen[j];
                if (prefix::prefix_contains(chosen, other) || prefix::prefix_contains(other, chosen)) {
                    status = "overlaps " + level.requests[j].name;
                    break;
                }
            }
        }

        std::cout << std::left << std::setw(20) << prefix::format_prefix(chosen) << std::right
                  << std::setw(7) << usable << std::setw(7) << addresses << std::setw(7) << waste
                  << "  " << std::left << status << "\n";
    }
    print_operations_summary(level);
}

void print_report(const PlanState& state) {
    print_table(state);
    std::cout << "\n" << prefix::format_plan_tree(state.level, state.allocations()) << "\n";
    std::cout << prefix::format_score(prefix::score_plan(state.level, state.allocations()));
}

void print_operations(const PlanState& state, const prefix::OperationsOptions& options) {
    const prefix::OperationsReport report =
        prefix::evaluate_operations(state.level, state.allocations(), options);
    std::cout << "\n" << prefix::format_operations_report(report);
}

void print_usage(const char* program) {
    std::cout << "Usage: " << program << " [level-file] [options]\n"
              << "\n"
              << "Options:\n"
              << "  --auto           solve the level, print the report and exit\n"
              << "  --packets <N>    operations simulation packet count (overrides level default)\n"
              << "  --seed <N>       operations simulation RNG seed (overrides level default)\n"
              << "  --rate <pps>     override Poisson arrival rate for operations\n"
              << "  --help           show this help\n"
              << "\n"
              << "Without a level file the built-in vlsm-101 planning level is used.\n"
              << "Use levels\\branch-office.net for a level with planning + operations.\n";
}

bool parse_u64(const std::string& text, std::uint64_t& out) {
    try {
        std::size_t pos = 0;
        const unsigned long long value = std::stoull(text, &pos, 10);
        if (pos != text.size()) {
            return false;
        }
        out = static_cast<std::uint64_t>(value);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool parse_positive_double(const std::string& text, double& out) {
    try {
        std::size_t pos = 0;
        const double value = std::stod(text, &pos);
        if (pos != text.size() || !std::isfinite(value) || !(value > 0.0)) {
            return false;
        }
        out = value;
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

} // namespace

int main(int argc, char** argv) {
    bool auto_mode = false;
    std::optional<std::string> level_path;
    prefix::OperationsOptions operations_options;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            print_usage(argv[0]);
            return 0;
        }
        if (arg == "--auto") {
            auto_mode = true;
        } else if (arg == "--packets") {
            std::uint64_t value = 0;
            if (i + 1 >= argc || !parse_u64(argv[++i], value) || value == 0) {
                std::cerr << "error: --packets requires a positive integer\n";
                return 2;
            }
            operations_options.packets = value;
        } else if (arg == "--seed") {
            std::uint64_t value = 0;
            if (i + 1 >= argc || !parse_u64(argv[++i], value)) {
                std::cerr << "error: --seed requires a non-negative integer\n";
                return 2;
            }
            operations_options.seed = value;
        } else if (arg == "--rate") {
            double value = 0.0;
            if (i + 1 >= argc || !parse_positive_double(argv[++i], value)) {
                std::cerr << "error: --rate requires a positive number\n";
                return 2;
            }
            operations_options.rate_override_pps = value;
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "error: unknown option " << arg << "\n";
            print_usage(argv[0]);
            return 2;
        } else if (!level_path.has_value()) {
            level_path = arg;
        } else {
            std::cerr << "error: multiple level files given\n";
            return 2;
        }
    }

    prefix::Level level;
    try {
        level = level_path.has_value() ? prefix::load_level_file(*level_path)
                                       : prefix::parse_level(prefix::default_level_text());
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }

    PlanState state(level);

    if (auto_mode) {
        const prefix::VlsmSolution solution = prefix::solve_vlsm(level);
        if (!solution.feasible) {
            std::cerr << "error: " << solution.error << "\n";
            return 1;
        }
        for (std::size_t i = 0; i < state.chosen.size(); ++i) {
            state.chosen[i] = solution.allocations[i].prefix;
        }
        print_report(state);
        if (level.operations.enabled) {
            print_operations(state, operations_options);
        }
        return 0;
    }

    std::cout << "== Prefix / 前缀 — VLSM planner (v2) ==\n"
              << "Type 'help' for commands.\n\n";
    print_table(state);

    std::string line;
    for (;;) {
        std::cout << "\nprefix> " << std::flush;
        if (!std::getline(std::cin, line)) {
            break;
        }
        std::istringstream input(line);
        std::string command;
        input >> command;
        if (command.empty()) {
            continue;
        }

        if (command == "help") {
            print_help();
        } else if (command == "list" || command == "show") {
            print_table(state);
        } else if (command == "tree") {
            std::cout << prefix::format_plan_tree(level, state.allocations());
        } else if (command == "submit" || command == "check") {
            print_report(state);
            const prefix::PlanScore score = prefix::score_plan(level, state.allocations());
            if (!score.valid) {
                std::cout << "Plan is not complete or not valid yet.\n";
            } else if (level.operations.enabled) {
                const prefix::OperationsReport report =
                    prefix::evaluate_operations(level, state.allocations(), operations_options);
                std::cout << "\n" << prefix::format_operations_report(report);
                if (report.valid_plan && report.stars == 3) {
                    std::cout << "Perfect plan!\n";
                } else if (report.valid_plan) {
                    std::cout << "Plan valid. Improve planning or operations for 3 stars.\n";
                }
            } else if (score.stars == 3) {
                std::cout << "Perfect plan!\n";
            } else {
                std::cout << "Plan valid. Reduce extra waste or aggregate more routes for 3 stars.\n";
            }
        } else if (command == "run") {
            if (!level.operations.enabled) {
                std::cout << "this level has no operations config\n";
            } else {
                print_table(state);
                print_operations(state, operations_options);
            }
        } else if (command == "auto") {
            const prefix::VlsmSolution solution = prefix::solve_vlsm(level);
            if (!solution.feasible) {
                std::cout << "solver failed: " << solution.error << "\n";
            } else {
                for (std::size_t i = 0; i < state.chosen.size(); ++i) {
                    state.chosen[i] = solution.allocations[i].prefix;
                }
                std::cout << "solver filled " << solution.allocations.size() << " subnets ("
                          << solution.allocated_addresses << " addresses, "
                          << solution.aggregated_routes << " aggregated routes)\n";
                print_report(state);
                if (level.operations.enabled) {
                    print_operations(state, operations_options);
                }
            }
        } else if (command == "alloc") {
            std::string name;
            std::string prefix_text;
            std::string extra;
            if (!(input >> name >> prefix_text) || (input >> extra)) {
                std::cout << "usage: alloc <subnet> <cidr>\n";
                continue;
            }
            const int index = find_request(level, name);
            if (index < 0) {
                std::cout << "unknown subnet: " << name << "\n";
                continue;
            }
            const std::optional<prefix::IpPrefix> parsed = prefix::parse_prefix(prefix_text);
            if (!parsed.has_value()) {
                std::cout << "invalid prefix: " << prefix_text << "\n";
                continue;
            }
            const prefix::SubnetRequest& request = level.requests[static_cast<std::size_t>(index)];
            if (!prefix::prefix_contains(level.base_block, *parsed)) {
                std::cout << "error: " << prefix::format_prefix(*parsed) << " is outside base block "
                          << prefix::format_prefix(level.base_block) << "\n";
                continue;
            }
            const std::uint64_t usable = prefix::usable_hosts(*parsed);
            if (usable < request.required_hosts) {
                std::cout << "error: " << prefix::format_prefix(*parsed) << " has " << usable
                          << " usable hosts, but " << name << " needs " << request.required_hosts
                          << "\n";
                continue;
            }
            bool conflict = false;
            for (std::size_t j = 0; j < state.chosen.size(); ++j) {
                if (static_cast<int>(j) == index || !state.chosen[j].has_value()) {
                    continue;
                }
                const prefix::IpPrefix& other = *state.chosen[j];
                if (prefix::prefix_contains(*parsed, other) || prefix::prefix_contains(other, *parsed)) {
                    std::cout << "error: " << prefix::format_prefix(*parsed) << " overlaps "
                              << level.requests[j].name << " " << prefix::format_prefix(other)
                              << "\n";
                    conflict = true;
                    break;
                }
            }
            if (conflict) {
                continue;
            }
            state.chosen[static_cast<std::size_t>(index)] = *parsed;
            std::cout << "allocated " << name << " -> " << prefix::format_prefix(*parsed) << " ("
                      << usable << " usable hosts, needs " << request.required_hosts << ")\n";
        } else if (command == "unalloc") {
            std::string name;
            std::string extra;
            if (!(input >> name) || (input >> extra)) {
                std::cout << "usage: unalloc <subnet>\n";
                continue;
            }
            const int index = find_request(level, name);
            if (index < 0) {
                std::cout << "unknown subnet: " << name << "\n";
                continue;
            }
            if (!state.chosen[static_cast<std::size_t>(index)].has_value()) {
                std::cout << "subnet " << name << " is not allocated\n";
                continue;
            }
            state.chosen[static_cast<std::size_t>(index)].reset();
            std::cout << "unallocated " << name << "\n";
        } else if (command == "reset") {
            for (auto& slot : state.chosen) {
                slot.reset();
            }
            std::cout << "all allocations cleared\n";
        } else if (command == "quit" || command == "exit") {
            break;
        } else {
            std::cout << "unknown command: " << command << " (type 'help' for commands)\n";
        }
    }

    return 0;
}
