#include "test_framework.hpp"

#include "prefix/scenario.hpp"
#include "prefix/simulator.hpp"

#include <cstdint>
#include <string>

using namespace prefix;

namespace {

Scenario parse_ok(const std::string& text) {
    return parse_scenario(text);
}

} // namespace

TEST_CASE(simulator_single_packet_latency) {
    const std::string text =
        "name latency\n"
        "host a 10.0.0.1\n"
        "host b 10.0.0.2\n"
        "router r\n"
        "link a r 100 1 10\n"
        "link r b 100 1 10\n"
        "route r 10.0.0.2/32 b\n"
        "rate 1\n"
        "source a 1\n"
        "dest b 1\n"
        "size 1000 1000\n";
    const Scenario scenario = parse_ok(text);

    SimulationOptions options;
    options.packets = 1;
    options.seed = 1;
    const SimulationResult result = run_simulation(scenario, options);

    CHECK_EQ(result.stats.sent, std::uint64_t{1});
    CHECK_EQ(result.stats.delivered, std::uint64_t{1});
    CHECK_EQ(result.stats.dropped(), std::uint64_t{0});
    CHECK_EQ(result.stats.latencies_ms.size(), std::size_t{1});
    // Two 100 Mbps links: 1 ms latency + 0.08 ms serialization each.
    CHECK_NEAR(result.stats.latencies_ms[0], 2.16, 1e-9);
    CHECK_NEAR(result.stats.avg_hops(), 2.0, 1e-12);
}

TEST_CASE(simulator_bottleneck_drops_when_queue_full) {
    const std::string text =
        "name bottleneck\n"
        "host a 10.0.0.1\n"
        "host b 10.0.0.2\n"
        "router r\n"
        "link a r 100 1 64\n"
        "link r b 1 1 1\n"
        "route r 10.0.0.2/32 b\n"
        "rate 10000\n"
        "source a 1\n"
        "dest b 1\n"
        "size 1000 1000\n";
    const Scenario scenario = parse_ok(text);

    SimulationOptions options;
    options.packets = 200;
    options.seed = 7;
    const SimulationResult result = run_simulation(scenario, options);

    CHECK_EQ(result.stats.sent, std::uint64_t{200});
    CHECK_EQ(result.stats.delivered + result.stats.dropped(), result.stats.sent);
    // 200 packets arrive in ~20 ms, but the 1 Mbps link needs 8 ms per packet.
    CHECK(result.stats.delivered >= 2);
    CHECK(result.stats.delivered <= 5);
    CHECK(result.stats.dropped_queue_full >= 190);
}

TEST_CASE(simulator_drops_when_no_route) {
    const std::string text =
        "name noroute\n"
        "host a 10.0.0.1\n"
        "host b 10.0.0.2\n"
        "router r\n"
        "link a r 100 1 10\n"
        "link r b 100 1 10\n"
        "rate 100\n"
        "source a 1\n"
        "dest b 1\n"
        "size 100 100\n";
    const Scenario scenario = parse_ok(text);

    SimulationOptions options;
    options.packets = 50;
    options.seed = 5;
    const SimulationResult result = run_simulation(scenario, options);

    CHECK_EQ(result.stats.sent, std::uint64_t{50});
    CHECK_EQ(result.stats.delivered, std::uint64_t{0});
    CHECK_EQ(result.stats.dropped_no_route, std::uint64_t{50});
}

TEST_CASE(simulator_drops_when_ttl_expires_in_routing_loop) {
    const std::string text =
        "name loop\n"
        "host a 10.0.0.1\n"
        "host b 10.0.0.2\n"
        "router r1\n"
        "router r2\n"
        "link a r1 100 1 16\n"
        "link r1 r2 100 1 16\n"
        "route r1 10.0.0.2/32 r2\n"
        "route r2 10.0.0.2/32 r1\n"
        "rate 100\n"
        "source a 1\n"
        "dest b 1\n"
        "size 100 100\n";
    const Scenario scenario = parse_ok(text);

    SimulationOptions options;
    options.packets = 5;
    options.seed = 3;
    const SimulationResult result = run_simulation(scenario, options);

    CHECK_EQ(result.stats.sent, std::uint64_t{5});
    CHECK_EQ(result.stats.delivered, std::uint64_t{0});
    CHECK_EQ(result.stats.dropped_ttl, std::uint64_t{5});
}

TEST_CASE(simulator_drops_when_next_hop_not_connected) {
    const std::string text =
        "name nolink\n"
        "host a 10.0.0.1\n"
        "host b 10.0.0.2\n"
        "router r\n"
        "link a r 100 1 10\n"
        "route r 10.0.0.2/32 b\n"
        "rate 100\n"
        "source a 1\n"
        "dest b 1\n"
        "size 100 100\n";
    const Scenario scenario = parse_ok(text);

    SimulationOptions options;
    options.packets = 10;
    options.seed = 11;
    const SimulationResult result = run_simulation(scenario, options);

    CHECK_EQ(result.stats.sent, std::uint64_t{10});
    CHECK_EQ(result.stats.delivered, std::uint64_t{0});
    CHECK_EQ(result.stats.dropped_no_link, std::uint64_t{10});
}

TEST_CASE(simulator_is_deterministic_for_same_seed) {
    const Scenario scenario = parse_scenario(default_scenario_text());
    SimulationOptions options;
    options.packets = 300;
    options.seed = 123;

    const SimulationResult first = run_simulation(scenario, options);
    const SimulationResult second = run_simulation(scenario, options);

    CHECK_EQ(first.stats.sent, second.stats.sent);
    CHECK_EQ(first.stats.delivered, second.stats.delivered);
    CHECK_EQ(first.stats.dropped(), second.stats.dropped());
    CHECK_EQ(first.stats.dropped_queue_full, second.stats.dropped_queue_full);
    CHECK_EQ(first.stats.latencies_ms.size(), second.stats.latencies_ms.size());
    CHECK_NEAR(first.stats.avg_latency_ms(), second.stats.avg_latency_ms(), 1e-12);
    CHECK_NEAR(first.simulated_until_ms, second.simulated_until_ms, 1e-12);
}

TEST_CASE(default_scenario_simulation_is_consistent) {
    const Scenario scenario = parse_scenario(default_scenario_text());
    SimulationOptions options;
    options.packets = 500;
    options.seed = 42;
    const SimulationResult result = run_simulation(scenario, options);

    CHECK_EQ(result.stats.sent, std::uint64_t{500});
    CHECK_EQ(result.stats.delivered + result.stats.dropped(), result.stats.sent);
    CHECK(result.stats.delivered > 0);
    CHECK_EQ(result.stats.latencies_ms.size(), static_cast<std::size_t>(result.stats.delivered));
    CHECK(result.stats.percentile_latency_ms(95.0) >= result.stats.percentile_latency_ms(50.0));
    CHECK(result.stats.avg_latency_ms() >= result.stats.min_latency_ms());
    CHECK(result.stats.avg_latency_ms() <= result.stats.max_latency_ms());
    CHECK_NEAR(result.stats.avg_hops(), 3.0, 1e-12);
}

TEST_CASE(simulator_handles_zero_packets) {
    const Scenario scenario = parse_scenario(default_scenario_text());
    SimulationOptions options;
    options.packets = 0;
    const SimulationResult result = run_simulation(scenario, options);

    CHECK_EQ(result.stats.sent, std::uint64_t{0});
    CHECK_EQ(result.stats.delivered, std::uint64_t{0});
    CHECK_EQ(result.stats.dropped(), std::uint64_t{0});
    CHECK_NEAR(result.simulated_until_ms, 0.0, 1e-12);
}
