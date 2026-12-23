#include "test_framework.hpp"

#include "prefix/scenario.hpp"

#include <string>

using namespace prefix;

namespace {

void expect_scenario_error(const std::string& text, const std::string& needle) {
    try {
        (void)parse_scenario(text);
    } catch (const ScenarioError& e) {
        const std::string message = e.what();
        CHECK(message.find(needle) != std::string::npos);
        return;
    }
    CHECK(false && "expected ScenarioError");
}

} // namespace

TEST_CASE(default_scenario_parses) {
    const Scenario scenario = parse_scenario(default_scenario_text());
    CHECK(scenario.name == "demo-office");
    CHECK_EQ(scenario.topology.node_count(), 5);
    CHECK_EQ(scenario.topology.link_count(), 4);
    CHECK_EQ(scenario.routes.size(), std::size_t{5});
    CHECK_EQ(scenario.traffic.sources.size(), std::size_t{2});
    CHECK_EQ(scenario.traffic.destinations.size(), std::size_t{1});
    CHECK(scenario.traffic.rate_pps > 0.0);
    CHECK_EQ(scenario.topology.find_node("h1"), 0);
    CHECK_EQ(scenario.topology.find_node("r2"), 4);
    CHECK_EQ(scenario.topology.find_link(0, 3), 0);
}

TEST_CASE(scenario_parser_handles_comments_and_crlf) {
    const std::string text =
        "# comment\r\n"
        "name tiny net\r\n"
        "\r\n"
        "host a 192.168.0.1 # trailing comment\r\n"
        "host b 192.168.0.2\r\n"
        "router r\r\n"
        "link a r 100 1 8\r\n"
        "link r b 100 1 8\r\n"
        "route r 192.168.0.2/32 b\r\n"
        "rate 50\r\n"
        "source a 1\r\n"
        "dest b 1\r\n"
        "size 100 200\r\n";

    const Scenario scenario = parse_scenario(text);
    CHECK(scenario.name == "tiny net");
    CHECK_EQ(scenario.topology.node_count(), 3);
    CHECK_EQ(scenario.topology.find_node("r"), 2);
    CHECK_EQ(scenario.topology.find_link(0, 2), 0);
    CHECK_EQ(scenario.traffic.min_size_bytes, 100);
    CHECK_EQ(scenario.traffic.max_size_bytes, 200);
    CHECK_NEAR(scenario.traffic.rate_pps, 50.0, 1e-12);
}

TEST_CASE(scenario_parser_rejects_bad_input) {
    expect_scenario_error("bogus x\n", "line 1");
    expect_scenario_error("host a 10.0.0.1\nhost a 10.0.0.2\n", "duplicate");
    expect_scenario_error("host a 10.0.0.1\nhost b 10.0.0.1\n", "duplicate");
    expect_scenario_error("host a 10.0.0.1\nrouter r\nroute a 10.0.0.0/24 r\n", "router");
    expect_scenario_error("host a 10.0.0.1\nrouter r\nroute r 10.0.0.0/33 a\n", "prefix");
    expect_scenario_error("host a 10.0.0.1\nrouter r\nlink a r 0 1 4\n", "bandwidth");
    expect_scenario_error("host a 10.0.0.1\nrouter r\nlink a r 100 1 0\n", "queue capacity");
    expect_scenario_error("host a 10.0.0.1\nrouter r\nlink a r 100 1 4\nlink a r 100 1 4\n", "duplicate");
    expect_scenario_error("host a 10.0.0.1\nhost b 10.0.0.2\nrate 10\nsource a 1\ndest b 1\nsize 500 100\n", "size");
    expect_scenario_error("host a 10.0.0.1\nhost b 10.0.0.2\nrate 10\nsource a -1\ndest b 1\n", "weight");
    expect_scenario_error("host a 10.0.0.1\nhost b 10.0.0.2\nrate 10\nsource a 0\ndest b 1\n", "sum");
    expect_scenario_error("host a 10.0.0.1\nhost b 10.0.0.2\nrate 10\nsource a 1\ndest b 0\n", "sum");
    expect_scenario_error("host a 10.0.0.1\nhost b 10.0.0.2\nrate 10\nsource a 1\n", "no traffic destinations");
    expect_scenario_error("host a 10.0.0.1\nhost b 10.0.0.2\nrate 10\nsource a 1\ndest b 1\nsource r 1\n", "unknown host");
    expect_scenario_error("host a 10.0.0.1\nhost b 10.0.0.2\nrate 0\nsource a 1\ndest b 1\n", "rate");
}

TEST_CASE(scenario_loader_reports_missing_file) {
    try {
        (void)load_scenario_file("definitely_missing_scenario_file.net");
    } catch (const ScenarioError& e) {
        const std::string message = e.what();
        CHECK(message.find("cannot open") != std::string::npos);
        return;
    }
    CHECK(false && "expected ScenarioError");
}
