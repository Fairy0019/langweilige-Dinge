#include "test_framework.hpp"

#include "prefix/scenario.hpp"
#include "prefix/simulator.hpp"

#include <cstdint>
#include <string>

using namespace prefix;

namespace {

std::string acl_scenario(const std::string& acl_lines, const std::string& flow_or_sources) {
    return "name acl-test\n"
           "host a 10.0.0.1\n"
           "host b 10.0.0.2\n"
           "host c 10.0.0.3\n"
           "router r\n"
           "link a r 100 1 16\n"
           "link r b 100 1 16\n"
           "link r c 100 1 16\n"
           "route r 10.0.0.2/32 b\n"
           "route r 10.0.0.3/32 c\n" +
           acl_lines + "rate 100\n" + flow_or_sources + "size 100 100\n";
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

TEST_CASE(acl_parser_accepts_rules_in_order) {
    const Scenario scenario = parse_scenario(
        acl_scenario("acl r deny 10.0.0.2/32\nacl r permit 10.0.0.0/24\n", "source a 1\ndest b 1\n"));
    CHECK_EQ(scenario.acls.size(), std::size_t{2});
    CHECK(scenario.acls[0].router == scenario.topology.find_node("r"));
    CHECK(!scenario.acls[0].permit);
    CHECK_EQ(format_prefix(scenario.acls[0].prefix), "10.0.0.2/32");
    CHECK(scenario.acls[1].permit);
    CHECK_EQ(format_prefix(scenario.acls[1].prefix), "10.0.0.0/24");
}

TEST_CASE(acl_parser_rejects_bad_rules) {
    const std::string topology =
        "host a 10.0.0.1\nhost b 10.0.0.2\nrouter r\n"
        "link a r 100 1 16\nlink r b 100 1 16\nroute r 10.0.0.2/32 b\n";
    expect_scenario_error(topology + "acl r deny\n", "usage");
    expect_scenario_error(topology + "acl x deny 10.0.0.0/24\n", "unknown router");
    expect_scenario_error(topology + "acl a deny 10.0.0.0/24\n", "must be a router");
    expect_scenario_error(topology + "acl r block 10.0.0.0/24\n", "permit");
    expect_scenario_error(topology + "acl r deny 10.0.0.0/33\n", "invalid acl prefix");
}

TEST_CASE(acl_denies_matching_destination_prefix) {
    const Scenario scenario = parse_scenario(acl_scenario(
        "acl r deny 10.0.0.2/32\nacl r permit 10.0.0.0/24\n",
        "flow a b 1\nflow a c 1\n"));
    SimulationOptions options;
    options.packets = 200;
    options.seed = 1;
    const SimulationResult result = run_simulation(scenario, options);

    CHECK_EQ(result.stats.sent, std::uint64_t{200});
    CHECK(result.stats.delivered > 0);
    CHECK(result.stats.dropped_acl > 0);
    CHECK_EQ(result.stats.delivered + result.stats.dropped_acl, result.stats.sent);
    CHECK_EQ(result.stats.dropped_no_route, std::uint64_t{0});
    CHECK_EQ(result.stats.dropped_ttl, std::uint64_t{0});
    CHECK_EQ(result.stats.dropped_queue_full, std::uint64_t{0});
    CHECK_EQ(result.stats.dropped_no_link, std::uint64_t{0});
    CHECK_EQ(result.stats.dropped(), result.stats.dropped_acl);
}

TEST_CASE(acl_first_match_wins_and_default_is_permit) {
    SimulationOptions options;
    options.packets = 50;
    options.seed = 3;

    const Scenario denied = parse_scenario(
        acl_scenario("acl r deny 10.0.0.2/32\nacl r permit 10.0.0.0/24\n", "flow a b 1\n"));
    const SimulationResult denied_result = run_simulation(denied, options);
    CHECK_EQ(denied_result.stats.sent, std::uint64_t{50});
    CHECK_EQ(denied_result.stats.delivered, std::uint64_t{0});
    CHECK_EQ(denied_result.stats.dropped_acl, std::uint64_t{50});

    const Scenario permitted = parse_scenario(
        acl_scenario("acl r permit 10.0.0.2/32\nacl r deny 10.0.0.0/24\n", "flow a b 1\n"));
    const SimulationResult permitted_result = run_simulation(permitted, options);
    CHECK_EQ(permitted_result.stats.sent, std::uint64_t{50});
    CHECK_EQ(permitted_result.stats.delivered, std::uint64_t{50});
    CHECK_EQ(permitted_result.stats.dropped_acl, std::uint64_t{0});

    const Scenario default_permit = parse_scenario(acl_scenario("", "flow a b 1\n"));
    const SimulationResult default_result = run_simulation(default_permit, options);
    CHECK_EQ(default_result.stats.delivered, std::uint64_t{50});
    CHECK_EQ(default_result.stats.dropped_acl, std::uint64_t{0});
}

TEST_CASE(acl_applies_at_the_router_where_it_is_configured) {
    const std::string text =
        "name acl-path\n"
        "host a 10.0.0.1\n"
        "host b 10.0.0.2\n"
        "router r1\n"
        "router r2\n"
        "link a r1 100 1 16\n"
        "link r1 r2 100 1 16\n"
        "link r2 b 100 1 16\n"
        "route r1 10.0.0.2/32 r2\n"
        "route r2 10.0.0.2/32 b\n"
        "acl r1 permit 10.0.0.2/32\n"
        "acl r2 deny 10.0.0.2/32\n"
        "rate 100\n"
        "flow a b 1\n"
        "size 100 100\n";
    const Scenario scenario = parse_scenario(text);
    SimulationOptions options;
    options.packets = 20;
    options.seed = 9;
    const SimulationResult result = run_simulation(scenario, options);
    CHECK_EQ(result.stats.sent, std::uint64_t{20});
    CHECK_EQ(result.stats.delivered, std::uint64_t{0});
    CHECK_EQ(result.stats.dropped_acl, std::uint64_t{20});
}
