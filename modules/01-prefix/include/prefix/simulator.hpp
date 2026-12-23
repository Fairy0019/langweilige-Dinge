#pragma once

#include "prefix/scenario.hpp"
#include "prefix/stats.hpp"

#include <cstdint>

namespace prefix {

struct SimulationOptions {
    std::uint64_t packets = 2000;
    std::uint64_t seed = 42;
    double rate_override_pps = 0.0; // <= 0 means use scenario.traffic.rate_pps
    std::uint64_t max_events = 50'000'000;
};

struct SimulationResult {
    Stats stats;
    double simulated_until_ms = 0.0;
};

SimulationResult run_simulation(const Scenario& scenario, const SimulationOptions& options);

} // namespace prefix
