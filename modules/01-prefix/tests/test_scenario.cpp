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

TEST_CASE(scenario_parser_supports_models_and_flows) {
    const std::string topology =
        "host a 10.0.0.1\n"
        "host b 10.0.0.2\n"
        "router r\n"
        "link a r 100 1 16\n"
        "link r b 100 1 16\n"
        "route r 10.0.0.2/32 b\n";

    const std::string model_text = topology +
        "arrivals mmpp 100 1000 2 8 high\n"
        "dest_model zipf 1.2\n"
        "rate 10\n"
        "source a 1\n"
        "dest b 1\n"
        "size 100 200\n";
    const Scenario models = parse_scenario(model_text);
    CHECK(models.traffic.arrival_model == ArrivalModel::MarkovModulatedPoisson);
    CHECK_NEAR(models.traffic.mmpp.low_rate_pps, 100.0, 1e-12);
    CHECK_NEAR(models.traffic.mmpp.high_rate_pps, 1000.0, 1e-12);
    CHECK_NEAR(models.traffic.mmpp.q_low_to_high, 2.0, 1e-12);
    CHECK_NEAR(models.traffic.mmpp.q_high_to_low, 8.0, 1e-12);
    CHECK(models.traffic.mmpp.start_high);
    CHECK(models.traffic.destination_model == DestinationModel::Zipf);
    CHECK_NEAR(models.traffic.zipf_exponent, 1.2, 1e-12);

    const std::string flow_text = topology +
        "flow a b 3\n"
        "rate 10\n"
        "size 100 100\n";
    const Scenario flows = parse_scenario(flow_text);
    CHECK(flows.traffic.sources.empty());
    CHECK(flows.traffic.destinations.empty());
    CHECK_EQ(flows.traffic.flows.size(), std::size_t{1});
    CHECK_EQ(flows.traffic.flows[0].src, 0);
    CHECK_EQ(flows.traffic.flows[0].dst, 1);
    CHECK_NEAR(flows.traffic.flows[0].weight, 3.0, 1e-12);

    const std::string uniform_text = topology +
        "dest_model uniform\n"
        "rate 10\n"
        "source a 1\n"
        "dest b 1\n";
    const Scenario uniform = parse_scenario(uniform_text);
    CHECK(uniform.traffic.destination_model == DestinationModel::Uniform);
}

TEST_CASE(scenario_parser_rejects_bad_models_and_flows) {
    const std::string topology =
        "host a 10.0.0.1\n"
        "host b 10.0.0.2\n"
        "router r\n"
        "link a r 100 1 16\n"
        "link r b 100 1 16\n";

    expect_scenario_error(topology + "dest_model weird\n", "unknown destination model");
    expect_scenario_error(topology + "dest_model zipf\n", "requires an exponent");
    expect_scenario_error(topology + "dest_model zipf -1\n", "non-negative");
    expect_scenario_error(topology + "dest_model uniform 2\n", "takes no exponent");
    expect_scenario_error(topology + "arrivals mmpp 100 1000 2 8\n", "usage");
    expect_scenario_error(topology + "arrivals mmpp 0 1000 2 8 low\n", "positive");
    expect_scenario_error(topology + "arrivals mmpp 100 1000 -1 8 low\n", "q_low_to_high");
    expect_scenario_error(topology + "arrivals mmpp 100 1000 2 8 mid\n", "initial state");
    expect_scenario_error(topology + "arrivals batch\n", "unknown arrival model");
    expect_scenario_error(topology + "flow a r 1\n", "endpoint must be a host");
    expect_scenario_error(topology + "flow a b -1\n", "weight");
    expect_scenario_error(topology + "flow a b 0\n", "sum");
}
