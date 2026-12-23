#include "prefix/scenario.hpp"
#include "prefix/simulator.hpp"
#include "prefix/stats.hpp"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <optional>
#include <string>

namespace {

void print_usage(const char* program) {
    std::cout << "Usage: " << program << " [scenario-file] [options]\n"
              << "\n"
              << "Options:\n"
              << "  --packets <N>   number of packets to send (default 2000)\n"
              << "  --seed <N>      RNG seed (default 42)\n"
              << "  --rate <pps>    override the scenario's Poisson arrival rate\n"
              << "  --show          print topology, routes and traffic before running\n"
              << "  --help          show this help\n"
              << "\n"
              << "Without a scenario file the built-in demo-office scenario is used.\n";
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

void print_scenario(const prefix::Scenario& scenario) {
    std::cout << "--- scenario: " << scenario.name << " ---\n";
    for (const prefix::Node& node : scenario.topology.nodes()) {
        std::cout << (node.kind == prefix::NodeKind::Host ? "host   " : "router ") << node.name;
        if (node.kind == prefix::NodeKind::Host) {
            std::cout << " " << prefix::format_ipv4(node.ip);
        }
        std::cout << "\n";
    }
    for (const prefix::Link& link : scenario.topology.links()) {
        std::cout << "link   " << scenario.topology.node(link.a).name << " <-> "
                  << scenario.topology.node(link.b).name << " bw=" << link.bandwidth_mbps
                  << "Mbps latency=" << link.latency_ms << "ms queue=" << link.queue_capacity << "\n";
    }
    for (const prefix::RouteConfig& route : scenario.routes) {
        std::cout << "route  " << scenario.topology.node(route.router).name << " "
                  << prefix::format_prefix(route.prefix) << " -> "
                  << scenario.topology.node(route.next_hop).name << "\n";
    }
    std::cout << "traffic rate=" << scenario.traffic.rate_pps << " pps, size="
              << scenario.traffic.min_size_bytes << ".." << scenario.traffic.max_size_bytes
              << " bytes\n";
    std::cout << "---\n";
}

} // namespace

int main(int argc, char** argv) {
    prefix::SimulationOptions options;
    std::optional<std::string> scenario_path;
    bool show = false;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            print_usage(argv[0]);
            return 0;
        }
        if (arg == "--show") {
            show = true;
        } else if (arg == "--packets") {
            if (i + 1 >= argc || !parse_u64(argv[++i], options.packets)) {
                std::cerr << "error: --packets requires a non-negative integer\n";
                return 2;
            }
        } else if (arg == "--seed") {
            if (i + 1 >= argc || !parse_u64(argv[++i], options.seed)) {
                std::cerr << "error: --seed requires a non-negative integer\n";
                return 2;
            }
        } else if (arg == "--rate") {
            if (i + 1 >= argc || !parse_positive_double(argv[++i], options.rate_override_pps)) {
                std::cerr << "error: --rate requires a positive number\n";
                return 2;
            }
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "error: unknown option " << arg << "\n";
            print_usage(argv[0]);
            return 2;
        } else if (!scenario_path.has_value()) {
            scenario_path = arg;
        } else {
            std::cerr << "error: multiple scenario files given\n";
            return 2;
        }
    }

    try {
        const prefix::Scenario scenario =
            scenario_path.has_value() ? prefix::load_scenario_file(*scenario_path)
                                      : prefix::parse_scenario(prefix::default_scenario_text());
        if (show) {
            print_scenario(scenario);
        }

        const prefix::SimulationResult result = prefix::run_simulation(scenario, options);
        const double rate = options.rate_override_pps > 0.0 ? options.rate_override_pps
                                                            : scenario.traffic.rate_pps;
        std::cout << "Scenario   : " << scenario.name << "\n";
        std::cout << "Packets    : " << options.packets << " (seed=" << options.seed
                  << ", rate=" << std::fixed << std::setprecision(1) << rate << " pps)\n";
        std::cout << prefix::format_stats(result.stats);
        std::cout << "Simulated  : " << std::fixed << std::setprecision(2)
                  << result.simulated_until_ms << " ms\n";
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }

    return 0;
}
