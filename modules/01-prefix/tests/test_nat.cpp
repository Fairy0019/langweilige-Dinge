#include "test_framework.hpp"

#include "prefix/scenario.hpp"
#include "prefix/simulator.hpp"

#include <cstdint>
#include <string>

using namespace prefix;

namespace {

std::string nat_scenario(const std::string& extra_lines) {
    return "name nat-test\n"
           "host ext 203.0.113.10\n"
           "host pub 203.0.113.80\n"
           "host web 10.0.0.10\n"
           "router r1\n"
           "router r2\n"
           "link ext r1 100 1 32\n"
           "link r1 r2 10 5 16\n"
           "link r2 web 100 1 32\n"
           "route r1 10.0.0.10/32 r2\n"
           "route r2 10.0.0.10/32 web\n" +
           extra_lines + "rate 100\n" + "source ext 1\n" + "dest pub 1\n" + "size 100 100\n";
}

void expect_scenario_error(const std::string& text, const std::string& needle) {
    try {
        (void)parse_scenario(text);
    } catch (const ScenarioError& e) {
        CHECK(std::string(e.what()).find(needle) != std::string::npos);
        return;
    }
    CHECK(false && "expected ScenarioError");
}

} // namespace

TEST_CASE(nat_parser_accepts_and_validates_rules) {
    const Scenario scenario = parse_scenario(nat_scenario("nat r1 203.0.113.80 web\n"));
    CHECK_EQ(scenario.nats.size(), std::size_t{1});
    CHECK(scenario.nats[0].router == scenario.topology.find_node("r1"));
    CHECK_EQ(format_ipv4(scenario.nats[0].public_ip), "203.0.113.80");
    CHECK(scenario.nats[0].inside_host == scenario.topology.find_node("web"));

    const std::string topology =
        "host ext 203.0.113.10\nhost web 10.0.0.10\nrouter r1\n"
        "link ext r1 100 1 32\nlink r1 web 100 1 32\nroute r1 10.0.0.10/32 web\n";
    expect_scenario_error(topology + "nat r1 203.0.113.80\n", "usage");
    expect_scenario_error(topology + "nat r9 203.0.113.80 web\n", "unknown router");
    expect_scenario_error(topology + "nat ext 203.0.113.80 web\n", "must be a router");
    expect_scenario_error(topology + "nat r1 999.0.0.1 web\n", "invalid nat public IP");
    expect_scenario_error(topology + "nat r1 203.0.113.80 nope\n", "unknown inside host");
    expect_scenario_error(topology + "nat r1 203.0.113.80 r1\n", "inside endpoint must be a host");
    expect_scenario_error(
        topology + "nat r1 203.0.113.80 web\nnat r1 203.0.113.80 web\n", "duplicate nat mapping");
}

TEST_CASE(nat_rewrites_public_destination_and_delivers_inside) {
    const Scenario scenario = parse_scenario(nat_scenario("nat r1 203.0.113.80 web\n"));
    SimulationOptions options;
    options.packets = 50;
    options.seed = 1;
    const SimulationResult result = run_simulation(scenario, options);

    CHECK_EQ(result.stats.sent, std::uint64_t{50});
    CHECK_EQ(result.stats.delivered, std::uint64_t{50});
    CHECK_EQ(result.stats.dropped(), std::uint64_t{0});
    CHECK_EQ(result.stats.nat_translations, std::uint64_t{50});
    CHECK_NEAR(result.stats.avg_hops(), 3.0, 1e-12);
    // 3 links: 100 Mbps (1 ms + 0.008 ms), 10 Mbps (5 ms + 0.08 ms), 100 Mbps.
    CHECK_NEAR(result.stats.avg_latency_ms(), 7.096, 1e-9);
}

TEST_CASE(nat_without_rule_or_denied_by_acl) {
    SimulationOptions options;
    options.packets = 40;
    options.seed = 2;

    const Scenario no_nat = parse_scenario(nat_scenario(""));
    const SimulationResult no_nat_result = run_simulation(no_nat, options);
    CHECK_EQ(no_nat_result.stats.delivered, std::uint64_t{0});
    CHECK_EQ(no_nat_result.stats.dropped_no_route, std::uint64_t{40});
    CHECK_EQ(no_nat_result.stats.nat_translations, std::uint64_t{0});

    // ACL is evaluated before NAT, so it matches the public destination IP.
    const Scenario denied = parse_scenario(
        nat_scenario("acl r1 deny 203.0.113.80/32\nnat r1 203.0.113.80 web\n"));
    const SimulationResult denied_result = run_simulation(denied, options);
    CHECK_EQ(denied_result.stats.delivered, std::uint64_t{0});
    CHECK_EQ(denied_result.stats.dropped_acl, std::uint64_t{40});
    CHECK_EQ(denied_result.stats.nat_translations, std::uint64_t{0});

    // The NAT rule only exists on r1; traffic arriving at r2 for the public
    // IP is not translated.
    const Scenario wrong_router = parse_scenario(nat_scenario("nat r2 203.0.113.80 web\n"));
    const SimulationResult wrong_result = run_simulation(wrong_router, options);
    CHECK_EQ(wrong_result.stats.delivered, std::uint64_t{0});
    CHECK_EQ(wrong_result.stats.nat_translations, std::uint64_t{0});
}
