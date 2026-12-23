#include "test_framework.hpp"

#include "prefix/level.hpp"
#include "prefix/vlsm.hpp"

#include <cstdint>
#include <string>
#include <vector>

using namespace prefix;

namespace {

IpPrefix pfx(const char* text) {
    const std::optional<IpPrefix> parsed = parse_prefix(text);
    CHECK(parsed.has_value());
    return *parsed;
}

std::vector<Allocation> allocations_from_solution(const VlsmSolution& solution) {
    std::vector<Allocation> allocations;
    for (const SubnetAllocation& allocation : solution.allocations) {
        allocations.push_back(Allocation{allocation.subnet, allocation.prefix});
    }
    return allocations;
}

void expect_validation_error(const Level& level, const std::vector<Allocation>& allocations,
                             const std::string& needle) {
    const PlanValidation validation = validate_plan(level, allocations);
    CHECK(!validation.valid);
    bool found = false;
    for (const std::string& error : validation.errors) {
        if (error.find(needle) != std::string::npos) {
            found = true;
            break;
        }
    }
    CHECK(found);
}

} // namespace

TEST_CASE(usable_hosts_counts) {
    CHECK_EQ(usable_hosts(0), std::uint64_t{4294967294ull});
    CHECK_EQ(usable_hosts(24), std::uint64_t{254});
    CHECK_EQ(usable_hosts(25), std::uint64_t{126});
    CHECK_EQ(usable_hosts(26), std::uint64_t{62});
    CHECK_EQ(usable_hosts(27), std::uint64_t{30});
    CHECK_EQ(usable_hosts(28), std::uint64_t{14});
    CHECK_EQ(usable_hosts(29), std::uint64_t{6});
    CHECK_EQ(usable_hosts(30), std::uint64_t{2});
    CHECK_EQ(usable_hosts(31), std::uint64_t{2});
    CHECK_EQ(usable_hosts(32), std::uint64_t{1});
    CHECK_EQ(usable_hosts(pfx("10.0.0.0/24")), std::uint64_t{254});
}

TEST_CASE(required_prefix_length_boundaries) {
    CHECK_EQ(static_cast<int>(*required_prefix_length(1)), 32);
    CHECK_EQ(static_cast<int>(*required_prefix_length(2)), 31);
    CHECK_EQ(static_cast<int>(*required_prefix_length(3)), 29);
    CHECK_EQ(static_cast<int>(*required_prefix_length(6)), 29);
    CHECK_EQ(static_cast<int>(*required_prefix_length(7)), 28);
    CHECK_EQ(static_cast<int>(*required_prefix_length(10)), 28);
    CHECK_EQ(static_cast<int>(*required_prefix_length(25)), 27);
    CHECK_EQ(static_cast<int>(*required_prefix_length(50)), 26);
    CHECK_EQ(static_cast<int>(*required_prefix_length(100)), 25);
    CHECK_EQ(static_cast<int>(*required_prefix_length(126)), 25);
    CHECK_EQ(static_cast<int>(*required_prefix_length(127)), 24);
    CHECK_EQ(static_cast<int>(*required_prefix_length(200)), 24);
    CHECK_EQ(static_cast<int>(*required_prefix_length(254)), 24);
    CHECK_EQ(static_cast<int>(*required_prefix_length(255)), 23);
    CHECK(!required_prefix_length(0).has_value());
    CHECK(!required_prefix_length(4294967295ull).has_value());
}

TEST_CASE(route_aggregation_merges_siblings) {
    CHECK_EQ(count_aggregated_routes({}), std::size_t{0});
    CHECK_EQ(count_aggregated_routes({pfx("10.0.0.0/24")}), std::size_t{1});
    CHECK_EQ(count_aggregated_routes({pfx("10.0.0.0/25"), pfx("10.0.0.128/25")}), std::size_t{1});
    CHECK_EQ(count_aggregated_routes({pfx("10.0.0.0/26"), pfx("10.0.0.64/26"), pfx("10.0.0.128/26"),
                                      pfx("10.0.0.192/26")}),
             std::size_t{1});
    CHECK_EQ(count_aggregated_routes({pfx("10.0.0.0/26"), pfx("10.0.0.64/26"), pfx("10.0.0.128/26")}),
             std::size_t{2});
    CHECK_EQ(count_aggregated_routes({pfx("10.0.0.0/25"), pfx("10.0.1.0/25")}), std::size_t{2});
    CHECK_EQ(count_aggregated_routes({pfx("10.0.0.0/24"), pfx("10.0.1.0/24")}), std::size_t{1});
}

TEST_CASE(vlsm_solver_handles_default_level) {
    const Level level = parse_level(default_level_text());
    const VlsmSolution solution = solve_vlsm(level);

    CHECK(solution.feasible);
    CHECK(solution.error.empty());
    CHECK_EQ(solution.allocations.size(), std::size_t{6});
    CHECK_EQ(solution.allocated_addresses, std::uint64_t{562});
    CHECK_EQ(solution.aggregated_routes, std::size_t{4});

    CHECK_EQ(format_prefix(solution.allocations[0].prefix), "192.168.0.0/24");
    CHECK_EQ(format_prefix(solution.allocations[1].prefix), "192.168.1.0/25");
    CHECK_EQ(format_prefix(solution.allocations[2].prefix), "192.168.1.128/25");
    CHECK_EQ(format_prefix(solution.allocations[3].prefix), "192.168.2.0/27");
    CHECK_EQ(format_prefix(solution.allocations[4].prefix), "192.168.2.32/28");
    CHECK_EQ(format_prefix(solution.allocations[5].prefix), "192.168.2.48/31");

    for (std::size_t i = 0; i < level.requests.size(); ++i) {
        CHECK(solution.allocations[i].subnet == level.requests[i].name);
        CHECK_EQ(solution.allocations[i].required_hosts, level.requests[i].required_hosts);
        CHECK(solution.allocations[i].usable >= level.requests[i].required_hosts);
        CHECK(solution.allocations[i].address_count >= solution.allocations[i].required_hosts);
        CHECK(prefix_contains(level.base_block, solution.allocations[i].prefix));
    }
}

TEST_CASE(vlsm_solver_reports_infeasible_levels) {
    const Level too_much =
        parse_level("name x\nbase 10.0.0.0/24\nsubnet a 200\nsubnet b 100\n");
    const VlsmSolution first = solve_vlsm(too_much);
    CHECK(!first.feasible);
    CHECK(first.error.find("not enough") != std::string::npos);

    const Level block_too_big =
        parse_level("name x\nbase 10.0.0.0/24\nsubnet a 300\n");
    const VlsmSolution second = solve_vlsm(block_too_big);
    CHECK(!second.feasible);
    CHECK(second.error.find("larger block") != std::string::npos);
}

TEST_CASE(plan_validation_accepts_solver_plan) {
    const Level level = parse_level(default_level_text());
    const VlsmSolution solution = solve_vlsm(level);
    const std::vector<Allocation> allocations = allocations_from_solution(solution);

    const PlanValidation validation = validate_plan(level, allocations);
    CHECK(validation.complete);
    CHECK(validation.valid);
    CHECK(validation.errors.empty());
    CHECK_EQ(validation.allocations.size(), std::size_t{6});
    CHECK_EQ(validation.allocations[0].address_count, std::uint64_t{256});
    CHECK_EQ(validation.allocations[0].wasted_addresses, std::uint64_t{56});
}

TEST_CASE(plan_validation_reports_each_error_kind) {
    const Level level = parse_level(default_level_text());
    const VlsmSolution solution = solve_vlsm(level);
    const std::vector<Allocation> good = allocations_from_solution(solution);

    std::vector<Allocation> missing = good;
    missing.pop_back();
    expect_validation_error(level, missing, "missing subnet: wan-link");
    CHECK(!validate_plan(level, missing).complete);

    std::vector<Allocation> overlap = good;
    overlap[2].prefix = overlap[1].prefix;
    expect_validation_error(level, overlap, "overlap");

    std::vector<Allocation> outside = good;
    outside[0].prefix = pfx("10.0.0.0/24");
    expect_validation_error(level, outside, "outside base block");

    std::vector<Allocation> too_small = good;
    too_small[0].prefix = pfx("192.168.0.0/25");
    expect_validation_error(level, too_small, "needs 200");

    std::vector<Allocation> unknown = good;
    unknown.push_back(Allocation{"nope", pfx("192.168.3.0/24")});
    expect_validation_error(level, unknown, "unknown subnet");

    std::vector<Allocation> duplicate = good;
    duplicate.push_back(good[0]);
    expect_validation_error(level, duplicate, "duplicate");

    std::vector<Allocation> bad_length = good;
    bad_length[0].prefix = IpPrefix{0x0A000000u, 33};
    expect_validation_error(level, bad_length, "invalid prefix length");
}

TEST_CASE(score_plan_rewards_optimal_solution) {
    const Level level = parse_level(default_level_text());
    const VlsmSolution solution = solve_vlsm(level);
    const PlanScore score = score_plan(level, allocations_from_solution(solution));

    CHECK(score.valid);
    CHECK_EQ(score.stars, 3);
    CHECK_EQ(score.score, 100);
    CHECK_EQ(score.required_total, std::uint64_t{437});
    CHECK_EQ(score.allocated_total, std::uint64_t{562});
    CHECK_EQ(score.optimal_allocated, std::uint64_t{562});
    CHECK_EQ(score.extra_waste, std::uint64_t{0});
    CHECK_EQ(score.aggregated_routes, std::size_t{4});
    CHECK_EQ(score.optimal_routes, std::size_t{4});
    CHECK_NEAR(score.waste_rate, 125.0 / 562.0, 1e-9);
}

TEST_CASE(score_plan_downgrades_suboptimal_plans) {
    const Level level = parse_level("name sub\nbase 10.0.0.0/24\nsubnet a 100\nsubnet b 20\n");
    const std::vector<Allocation> two_star = {
        Allocation{"a", pfx("10.0.0.0/25")},
        Allocation{"b", pfx("10.0.0.128/26")},
    };
    const PlanScore medium = score_plan(level, two_star);
    CHECK(medium.valid);
    CHECK_EQ(medium.stars, 2);
    CHECK_EQ(medium.score, 88);
    CHECK_EQ(medium.allocated_total, std::uint64_t{192});
    CHECK_EQ(medium.optimal_allocated, std::uint64_t{160});
    CHECK_EQ(medium.extra_waste, std::uint64_t{32});
    CHECK_EQ(medium.aggregated_routes, std::size_t{2});

    const Level wider = parse_level("name sub\nbase 10.0.0.0/23\nsubnet a 100\nsubnet b 20\n");
    const std::vector<Allocation> one_star = {
        Allocation{"a", pfx("10.0.0.0/24")},
        Allocation{"b", pfx("10.0.1.0/27")},
    };
    const PlanScore poor = score_plan(wider, one_star);
    CHECK(poor.valid);
    CHECK_EQ(poor.stars, 1);
    CHECK_EQ(poor.score, 69);
    CHECK_EQ(poor.allocated_total, std::uint64_t{288});
    CHECK_EQ(poor.optimal_allocated, std::uint64_t{160});
    CHECK_EQ(poor.extra_waste, std::uint64_t{128});
}

TEST_CASE(plan_tree_renders_allocations_and_aggregation) {
    const Level level = parse_level(default_level_text());
    const VlsmSolution solution = solve_vlsm(level);
    const std::string tree = format_plan_tree(level, allocations_from_solution(solution));

    CHECK(tree.find("192.168.0.0/22") != std::string::npos);
    CHECK(tree.find("hq") != std::string::npos);
    CHECK(tree.find("branch-a") != std::string::npos);
    CHECK(tree.find("branch-b") != std::string::npos);
    CHECK(tree.find("dmz") != std::string::npos);
    CHECK(tree.find("guest") != std::string::npos);
    CHECK(tree.find("wan-link") != std::string::npos);
    CHECK(tree.find("192.168.0.0/23") != std::string::npos);
    CHECK(tree.find("[aggregated route]") != std::string::npos);

    const std::string empty = format_plan_tree(level, {});
    CHECK(empty.find("no allocations yet") != std::string::npos);
}
