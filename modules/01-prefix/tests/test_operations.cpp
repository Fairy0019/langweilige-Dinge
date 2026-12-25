#include "test_framework.hpp"

#include "prefix/level.hpp"
#include "prefix/operations.hpp"
#include "prefix/vlsm.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

using namespace prefix;

namespace {

const char* kSimpleOpsLevel = R"(
name ops-simple
base 10.0.0.0/23
subnet a 100
subnet b 100
router r1
router r2
routerlink r1 r2 10 5 16
attach a r1 100 1 32
attach b r2 100 1 32
flow a b 1
rate 10
size 100 100
target_p95 50
packets 50
seed 1
)";

std::vector<Allocation> optimal_allocations(const Level& level) {
    const VlsmSolution solution = solve_vlsm(level);
    CHECK(solution.feasible);
    std::vector<Allocation> allocations;
    for (const SubnetAllocation& allocation : solution.allocations) {
        allocations.push_back(Allocation{allocation.subnet, allocation.prefix});
    }
    return allocations;
}

std::string next_hop_for(const Scenario& scenario, const std::string& router, const std::string& prefix) {
    for (const RouteConfig& route : scenario.routes) {
        if (scenario.topology.node(route.router).name == router &&
            format_prefix(route.prefix) == prefix) {
            return scenario.topology.node(route.next_hop).name;
        }
    }
    return "<missing>";
}

int route_count_for(const Scenario& scenario, const std::string& router) {
    int count = 0;
    for (const RouteConfig& route : scenario.routes) {
        if (scenario.topology.node(route.router).name == router) {
            ++count;
        }
    }
    return count;
}

void expect_level_error(const std::string& text, const std::string& needle) {
    try {
        (void)parse_level(text);
    } catch (const LevelError& e) {
        const std::string message = e.what();
        CHECK(message.find(needle) != std::string::npos);
        return;
    }
    CHECK(false && "expected LevelError");
}

} // namespace

TEST_CASE(operations_level_parses) {
    const Level level = parse_level(kSimpleOpsLevel);
    CHECK(level.operations.enabled);
    CHECK_EQ(level.operations.routers.size(), std::size_t{2});
    CHECK_EQ(level.operations.router_links.size(), std::size_t{1});
    CHECK_EQ(level.operations.attachments.size(), std::size_t{2});
    CHECK_EQ(level.operations.flows.size(), std::size_t{1});
    CHECK_NEAR(level.operations.rate_pps, 10.0, 1e-12);
    CHECK_EQ(level.operations.min_size_bytes, 100);
    CHECK_EQ(level.operations.max_size_bytes, 100);
    CHECK_NEAR(level.operations.target_p95_ms, 50.0, 1e-12);
    CHECK_EQ(level.operations.default_packets, std::uint64_t{50});
    CHECK_EQ(level.operations.default_seed, std::uint64_t{1});
    CHECK(level.operations.arrival_model == ArrivalModel::Poisson);

    const Level planning_only = parse_level(default_level_text());
    CHECK(!planning_only.operations.enabled);

    std::string mmpp_text = kSimpleOpsLevel;
    const std::string rate_line = "rate 10\n";
    const std::string mmpp_line = "arrivals mmpp 100 1000 2 8 high\n";
    mmpp_text.replace(mmpp_text.find(rate_line), rate_line.size(), mmpp_line);
    const Level mmpp_level = parse_level(mmpp_text);
    CHECK(mmpp_level.operations.arrival_model == ArrivalModel::MarkovModulatedPoisson);
    CHECK_NEAR(mmpp_level.operations.mmpp.low_rate_pps, 100.0, 1e-12);
    CHECK_NEAR(mmpp_level.operations.mmpp.high_rate_pps, 1000.0, 1e-12);
    CHECK_NEAR(mmpp_level.operations.mmpp.q_low_to_high, 2.0, 1e-12);
    CHECK_NEAR(mmpp_level.operations.mmpp.q_high_to_low, 8.0, 1e-12);
    CHECK(mmpp_level.operations.mmpp.start_high);
}

TEST_CASE(operations_level_rejects_bad_config) {
    expect_level_error(
        "base 10.0.0.0/24\nsubnet a 100\nsubnet b 100\nrouter r1\nattach a r1 100 1 16\nflow a b 1\n",
        "missing attach for subnet: b");
    expect_level_error(
        "base 10.0.0.0/24\nsubnet a 100\nsubnet b 100\nrouter r1\nattach a r1 100 1 16\nattach b r1 100 1 16\n",
        "requires at least one flow");
    expect_level_error(
        "base 10.0.0.0/24\nsubnet a 100\nrouter r1\nrouter r1\n", "duplicate router");
    expect_level_error(
        "base 10.0.0.0/24\nsubnet r1 100\nrouter r1\n", "router name conflicts with subnet name");
    expect_level_error(
        "base 10.0.0.0/24\nsubnet a 100\nrouter r1\nattach b r1 100 1 16\n", "unknown subnet");
    expect_level_error(
        "base 10.0.0.0/24\nsubnet a 100\nrouter r1\nattach a r9 100 1 16\n", "unknown router");
    expect_level_error(
        "base 10.0.0.0/24\nsubnet a 100\nrouter r1\nattach a r1 100 1 16\nattach a r1 100 1 16\n",
        "duplicate attach");
    expect_level_error(
        "base 10.0.0.0/24\nsubnet a 100\nsubnet b 100\nrouter r1\nattach a r1 100 1 16\nattach b r1 100 1 16\nflow a a 1\n",
        "must differ");
    expect_level_error(
        "base 10.0.0.0/24\nsubnet a 100\nsubnet b 100\nrouter r1\nrouter r2\nrouterlink r1 r3 10 1 16\n",
        "unknown router");
    expect_level_error(
        "base 10.0.0.0/24\nsubnet a 100\nsubnet b 100\nrouter r1\nrouter r2\nrouterlink r1 r2 10 1 16\nrouterlink r2 r1 10 1 16\n",
        "duplicate routerlink");
    expect_level_error(
        "base 10.0.0.0/24\nsubnet a 100\nrouter r1\nattach a r1 100 1 16\nflow a b 1\n",
        "unknown subnet");
    expect_level_error(kSimpleOpsLevel + std::string("routing bgp\n"), "unknown routing protocol");
    expect_level_error(kSimpleOpsLevel + std::string("routing\n"), "usage: routing");
}

TEST_CASE(operations_level_parses_routing_protocol) {
    const Level default_level = parse_level(kSimpleOpsLevel);
    CHECK(default_level.operations.routing_protocol == RoutingProtocol::Ospf);

    std::string rip_text = kSimpleOpsLevel;
    rip_text.replace(rip_text.find("rate 10"), std::string("rate 10").size(), "routing rip\nrate 10");
    const Level rip_level = parse_level(rip_text);
    CHECK(rip_level.operations.routing_protocol == RoutingProtocol::Rip);
}

TEST_CASE(operations_routing_protocol_changes_next_hop) {
    const std::string text =
        "name triangle\n"
        "base 10.0.0.0/23\n"
        "subnet a 100\n"
        "subnet b 100\n"
        "router r1\n"
        "router r2\n"
        "router r3\n"
        "routerlink r1 r2 100 1 16\n"
        "routerlink r2 r3 100 1 16\n"
        "routerlink r1 r3 100 10 16\n"
        "attach a r1 100 1 16\n"
        "attach b r3 100 1 16\n"
        "flow a b 1\n";
    const Level ospf_level = parse_level(text);
    const std::vector<Allocation> allocations = optimal_allocations(ospf_level);
    const Scenario ospf_scenario = build_operations_scenario(ospf_level, allocations);
    // OSPF: r1 -> r2 -> r3 costs 1 + 1 = 2 ms, direct r1 -> r3 costs 10 ms.
    CHECK_EQ(next_hop_for(ospf_scenario, "r1", "10.0.0.0/25"), "a");
    CHECK_EQ(next_hop_for(ospf_scenario, "r1", "10.0.0.128/25"), "r2");
    CHECK_EQ(next_hop_for(ospf_scenario, "r3", "10.0.0.128/25"), "b");

    std::string rip_text = text + "routing rip\n";
    const Level rip_level = parse_level(rip_text);
    const Scenario rip_scenario = build_operations_scenario(rip_level, allocations);
    // RIP: direct r1 -> r3 is 1 hop, r1 -> r2 -> r3 is 2 hops.
    CHECK_EQ(next_hop_for(rip_scenario, "r1", "10.0.0.128/25"), "r3");
    CHECK_EQ(next_hop_for(rip_scenario, "r3", "10.0.0.0/25"), "r1");

    const OperationsReport ospf_report = evaluate_operations(ospf_level, allocations);
    const OperationsReport rip_report = evaluate_operations(rip_level, allocations);
    CHECK(ospf_report.routing_protocol == RoutingProtocol::Ospf);
    CHECK(rip_report.routing_protocol == RoutingProtocol::Rip);
    CHECK(format_operations_report(ospf_report).find("routing=ospf") != std::string::npos);
    CHECK(format_operations_report(rip_report).find("routing=rip") != std::string::npos);
}

TEST_CASE(build_operations_scenario_creates_hosts_links_and_routes) {
    const Level level = parse_level(kSimpleOpsLevel);
    const std::vector<Allocation> allocations = optimal_allocations(level);
    const Scenario scenario = build_operations_scenario(level, allocations);

    CHECK_EQ(scenario.topology.node_count(), 4);
    CHECK_EQ(scenario.topology.link_count(), 3);
    CHECK_EQ(scenario.name, std::string("ops-simple"));

    const int host_a = scenario.topology.find_node("a");
    const int host_b = scenario.topology.find_node("b");
    CHECK(host_a >= 0);
    CHECK(host_b >= 0);
    CHECK(scenario.topology.node(host_a).kind == NodeKind::Host);
    CHECK_EQ(format_ipv4(scenario.topology.node(host_a).ip), "10.0.0.1");
    CHECK_EQ(format_ipv4(scenario.topology.node(host_b).ip), "10.0.0.129");

    CHECK_EQ(scenario.routes.size(), std::size_t{4});
    CHECK_EQ(route_count_for(scenario, "r1"), 2);
    CHECK_EQ(route_count_for(scenario, "r2"), 2);
    CHECK_EQ(next_hop_for(scenario, "r1", "10.0.0.0/25"), "a");
    CHECK_EQ(next_hop_for(scenario, "r1", "10.0.0.128/25"), "r2");
    CHECK_EQ(next_hop_for(scenario, "r2", "10.0.0.0/25"), "r1");
    CHECK_EQ(next_hop_for(scenario, "r2", "10.0.0.128/25"), "b");

    CHECK_EQ(scenario.traffic.flows.size(), std::size_t{1});
    CHECK_EQ(scenario.traffic.flows[0].src, host_a);
    CHECK_EQ(scenario.traffic.flows[0].dst, host_b);
    CHECK_NEAR(scenario.traffic.flows[0].weight, 1.0, 1e-12);
    CHECK_NEAR(scenario.traffic.rate_pps, 10.0, 1e-12);
}

TEST_CASE(build_operations_scenario_uses_shortest_paths_for_next_hop) {
    const std::string text =
        "name chain\n"
        "base 10.0.0.0/22\n"
        "subnet a 100\n"
        "subnet b 100\n"
        "subnet c 100\n"
        "router r1\n"
        "router r2\n"
        "router r3\n"
        "routerlink r1 r2 100 1 16\n"
        "routerlink r2 r3 100 1 16\n"
        "attach a r1 100 1 16\n"
        "attach b r3 100 1 16\n"
        "attach c r2 100 1 16\n"
        "flow a b 1\n";
    const Level level = parse_level(text);
    const std::vector<Allocation> allocations = optimal_allocations(level);
    const Scenario scenario = build_operations_scenario(level, allocations);

    CHECK_EQ(next_hop_for(scenario, "r1", "10.0.0.0/25"), "a");
    CHECK_EQ(next_hop_for(scenario, "r1", "10.0.1.0/25"), "r2");
    CHECK_EQ(next_hop_for(scenario, "r1", "10.0.0.128/25"), "r2");
    CHECK_EQ(next_hop_for(scenario, "r2", "10.0.0.0/25"), "r1");
    CHECK_EQ(next_hop_for(scenario, "r2", "10.0.0.128/25"), "r3");
    CHECK_EQ(next_hop_for(scenario, "r2", "10.0.1.0/25"), "c");
    CHECK_EQ(next_hop_for(scenario, "r3", "10.0.0.0/25"), "r2");
    CHECK_EQ(next_hop_for(scenario, "r3", "10.0.0.128/25"), "b");
    CHECK_EQ(next_hop_for(scenario, "r3", "10.0.1.0/25"), "r2");
}

TEST_CASE(build_operations_scenario_rejects_invalid_plans) {
    const Level level = parse_level(kSimpleOpsLevel);
    std::vector<Allocation> incomplete = optimal_allocations(level);
    incomplete.pop_back();
    bool threw = false;
    try {
        (void)build_operations_scenario(level, incomplete);
    } catch (const OperationsError& e) {
        threw = std::string(e.what()).find("plan is not valid") != std::string::npos;
    }
    CHECK(threw);

    const Level planning_only = parse_level(default_level_text());
    const std::vector<Allocation> planning_allocations = optimal_allocations(planning_only);
    threw = false;
    try {
        (void)build_operations_scenario(planning_only, planning_allocations);
    } catch (const OperationsError& e) {
        threw = std::string(e.what()).find("no operations config") != std::string::npos;
    }
    CHECK(threw);
}

TEST_CASE(evaluate_operations_rewards_optimal_plan) {
    const Level level = parse_level(kSimpleOpsLevel);
    const std::vector<Allocation> allocations = optimal_allocations(level);
    const OperationsReport report = evaluate_operations(level, allocations);

    CHECK(report.valid_plan);
    CHECK(report.errors.empty());
    CHECK(report.plan_score.valid);
    CHECK_EQ(report.plan_score.stars, 3);
    CHECK_EQ(report.host_count, std::size_t{2});
    CHECK_EQ(report.router_count, std::size_t{2});
    CHECK_EQ(report.route_count, std::size_t{4});
    CHECK_EQ(report.packets, std::uint64_t{50});
    CHECK_EQ(report.seed, std::uint64_t{1});
    CHECK_EQ(report.simulation.stats.sent, std::uint64_t{50});
    CHECK_EQ(report.simulation.stats.delivered, std::uint64_t{50});
    CHECK_EQ(report.simulation.stats.dropped(), std::uint64_t{0});
    CHECK(report.routing_protocol == RoutingProtocol::Ospf);
    CHECK(format_operations_report(report).find("routing=ospf") != std::string::npos);
    CHECK_NEAR(report.operations_score, 100.0, 1e-9);
    CHECK_NEAR(report.total_score, 100.0, 1e-9);
    CHECK_EQ(report.stars, 3);
}

TEST_CASE(evaluate_operations_penalizes_latency_and_planning) {
    std::string strict_text = kSimpleOpsLevel;
    strict_text.replace(strict_text.find("target_p95 50"), std::string("target_p95 50").size(),
                        "target_p95 5");
    const Level strict_level = parse_level(strict_text);
    const std::vector<Allocation> optimal = optimal_allocations(strict_level);
    const OperationsReport strict_report = evaluate_operations(strict_level, optimal);
    CHECK(strict_report.valid_plan);
    CHECK(strict_report.operations_score > 60.0);
    CHECK(strict_report.operations_score < 80.0);
    CHECK_EQ(strict_report.stars, 2);
    CHECK_NEAR(strict_report.total_score,
               0.4 * strict_report.plan_score.score + 0.6 * strict_report.operations_score, 1e-9);

    const Level level = parse_level(kSimpleOpsLevel);
    const std::vector<Allocation> poor_allocations = {
        Allocation{"a", *parse_prefix("10.0.0.0/24")},
        Allocation{"b", *parse_prefix("10.0.1.0/25")},
    };
    const OperationsReport poor_report = evaluate_operations(level, poor_allocations);
    CHECK(poor_report.valid_plan);
    CHECK(poor_report.plan_score.valid);
    CHECK_EQ(poor_report.plan_score.stars, 1);
    CHECK_EQ(poor_report.plan_score.optimal_routes, std::size_t{1});
    CHECK_EQ(poor_report.plan_score.aggregated_routes, std::size_t{2});
    CHECK_EQ(poor_report.simulation.stats.delivered, std::uint64_t{50});
    CHECK_NEAR(poor_report.operations_score, 100.0, 1e-9);
    CHECK_EQ(poor_report.stars, 1);
    CHECK_NEAR(poor_report.total_score,
               0.4 * poor_report.plan_score.score + 0.6 * poor_report.operations_score, 1e-9);
}

TEST_CASE(evaluate_operations_reports_invalid_plans_and_missing_config) {
    const Level level = parse_level(kSimpleOpsLevel);
    std::vector<Allocation> incomplete = optimal_allocations(level);
    incomplete.pop_back();
    const OperationsReport invalid = evaluate_operations(level, incomplete);
    CHECK(!invalid.valid_plan);
    CHECK(!invalid.errors.empty());
    CHECK_EQ(invalid.stars, 0);

    const Level planning_only = parse_level(default_level_text());
    const std::vector<Allocation> allocations = optimal_allocations(planning_only);
    const OperationsReport no_ops = evaluate_operations(planning_only, allocations);
    CHECK(!no_ops.valid_plan);
    CHECK(!no_ops.errors.empty());
    CHECK(no_ops.errors[0].find("no operations config") != std::string::npos);
}

TEST_CASE(evaluate_operations_honours_cli_overrides) {
    const Level level = parse_level(kSimpleOpsLevel);
    const std::vector<Allocation> allocations = optimal_allocations(level);
    OperationsOptions options;
    options.packets = 20;
    options.seed = 7;
    options.rate_override_pps = 5.0;
    const OperationsReport report = evaluate_operations(level, allocations, options);
    CHECK(report.valid_plan);
    CHECK_EQ(report.packets, std::uint64_t{20});
    CHECK_EQ(report.seed, std::uint64_t{7});
    CHECK_EQ(report.simulation.stats.sent, std::uint64_t{20});
    CHECK_NEAR(report.rate_pps, 5.0, 1e-12);
}

TEST_CASE(operations_level_with_mmpp_runs) {
    std::string text = kSimpleOpsLevel;
    const std::string rate_line = "rate 10\n";
    text.replace(text.find(rate_line), rate_line.size(), "arrivals mmpp 100 1000 2 8 low\n");
    const Level level = parse_level(text);
    const std::vector<Allocation> allocations = optimal_allocations(level);
    OperationsOptions options;
    options.packets = 30;
    options.seed = 3;
    const OperationsReport report = evaluate_operations(level, allocations, options);
    CHECK(report.valid_plan);
    CHECK(report.arrival_model == ArrivalModel::MarkovModulatedPoisson);
    CHECK_EQ(report.simulation.stats.sent, std::uint64_t{30});
    CHECK_EQ(report.simulation.stats.delivered + report.simulation.stats.dropped(), std::uint64_t{30});
}
