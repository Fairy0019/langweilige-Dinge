#include "test_framework.hpp"

#include "prefix/vlan_stp.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

using namespace prefix;

namespace {

template <class Function>
bool throws_invalid_argument(Function&& function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

bool contains_index(const std::vector<int>& indices, int value) {
    for (const int index : indices) {
        if (index == value) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE(disjoint_set_union_and_path_compression) {
    DisjointSet sets(5);
    CHECK_EQ(sets.components(), std::size_t{5});
    CHECK_EQ(sets.find(3), 3);
    CHECK(!sets.connected(0, 1));

    CHECK(sets.unite(0, 1));
    CHECK(!sets.unite(1, 0));
    CHECK(sets.connected(0, 1));
    CHECK_EQ(sets.components(), std::size_t{4});

    CHECK(sets.unite(2, 3));
    CHECK(sets.unite(0, 2));
    CHECK(sets.connected(1, 3));
    CHECK_EQ(sets.components(), std::size_t{2});
    CHECK_EQ(sets.find(3), sets.find(0));

    bool threw = false;
    try {
        (void)sets.find(5);
    } catch (const std::out_of_range&) {
        threw = true;
    }
    CHECK(threw);
}

TEST_CASE(stp_cost_table_and_effective_cost) {
    CHECK_EQ(stp_cost(10000.0), 2);
    CHECK_EQ(stp_cost(1000.0), 4);
    CHECK_EQ(stp_cost(100.0), 19);
    CHECK_EQ(stp_cost(10.0), 100);
    CHECK_EQ(stp_cost(1.0), 250);
    CHECK(throws_invalid_argument([] { (void)stp_cost(0.0); }));
    CHECK(throws_invalid_argument([] { (void)stp_cost(-1.0); }));
    CHECK(throws_invalid_argument([] { (void)stp_cost(std::numeric_limits<double>::quiet_NaN()); }));

    SwitchLink auto_cost{0, 1, 1000.0, 0, 0};
    CHECK_EQ(effective_link_cost(auto_cost), 4);
    SwitchLink explicit_cost{0, 1, 1000.0, 0, 7};
    CHECK_EQ(effective_link_cost(explicit_cost), 7);
    SwitchLink bad_cost{0, 1, 1000.0, 0, -1};
    CHECK(throws_invalid_argument([&] { (void)effective_link_cost(bad_cost); }));
}

TEST_CASE(spanning_tree_blocks_cycles_by_cost_and_index) {
    // 0--1 (4), 1--2 (4), 0--2 (19): link 2 is redundant and blocked.
    const std::vector<SwitchLink> triangle = {
        SwitchLink{0, 1, 1000.0, 0, 0},
        SwitchLink{1, 2, 1000.0, 0, 0},
        SwitchLink{0, 2, 100.0, 0, 0},
    };
    const StpResult triangle_stp = compute_spanning_tree(triangle, 3);
    CHECK(triangle_stp.forwarding == (std::vector<int>{0, 1}));
    CHECK(triangle_stp.blocked == (std::vector<int>{2}));
    CHECK_EQ(triangle_stp.total_cost, 8);

    // Equal costs: ties broken by input index -> links 0 and 1 win, 2 blocked.
    const std::vector<SwitchLink> equal = {
        SwitchLink{0, 1, 1000.0, 0, 0},
        SwitchLink{0, 2, 1000.0, 0, 0},
        SwitchLink{1, 2, 1000.0, 0, 0},
    };
    const StpResult equal_stp = compute_spanning_tree(equal, 3);
    CHECK(equal_stp.forwarding == (std::vector<int>{0, 1}));
    CHECK(equal_stp.blocked == (std::vector<int>{2}));
    CHECK_EQ(equal_stp.total_cost, 8);

    // Disconnected graph: spanning forest, no blocked links.
    const std::vector<SwitchLink> forest = {
        SwitchLink{0, 1, 1000.0, 0, 0},
        SwitchLink{2, 3, 100.0, 0, 0},
    };
    const StpResult forest_stp = compute_spanning_tree(forest, 4);
    CHECK(forest_stp.forwarding == (std::vector<int>{0, 1}));
    CHECK(forest_stp.blocked.empty());
    CHECK_EQ(forest_stp.total_cost, 23);
}

TEST_CASE(vlan_reachability_uses_forwarding_and_vlan_tags) {
    // A(0) --trunk-- B(1) --vlan10-- C(2) --trunk-- D(3)
    // plus blocked A-D(vlan10) and B-D(trunk).
    const std::vector<SwitchLink> links = {
        SwitchLink{0, 1, 1000.0, 0, 0},
        SwitchLink{1, 2, 1000.0, 10, 0},
        SwitchLink{2, 3, 100.0, 0, 0},
        SwitchLink{0, 3, 100.0, 10, 0},
        SwitchLink{1, 3, 100.0, 0, 0},
    };
    const StpResult stp = compute_spanning_tree(links, 4);
    CHECK(stp.forwarding == (std::vector<int>{0, 1, 2}));
    CHECK(stp.blocked == (std::vector<int>{3, 4}));
    CHECK_EQ(stp.total_cost, 27);

    CHECK(vlan_connected(4, links, stp, 10, 0, 2));
    CHECK(vlan_connected(4, links, stp, 10, 0, 3));
    CHECK(vlan_connected(4, links, stp, 10, 1, 3));
    CHECK(!vlan_connected(4, links, stp, 20, 0, 2));
    CHECK(!vlan_connected(4, links, stp, 20, 0, 3));
    CHECK(vlan_connected(4, links, stp, 20, 0, 1)); // trunk carries every VLAN
    CHECK(vlan_connected(4, links, stp, 20, 2, 3)); // trunk carries every VLAN
    CHECK(!vlan_connected(4, links, stp, 20, 1, 3)); // B-D is blocked

    // A blocked link cannot carry any VLAN even if its tag matches.
    StpResult no_forwarding;
    CHECK(!vlan_connected(4, links, no_forwarding, 10, 0, 1));
    CHECK(vlan_connected(4, links, no_forwarding, 10, 2, 2));

    CHECK(throws_invalid_argument([&] { (void)vlan_connected(4, links, stp, 0, 0, 1); }));
    CHECK(throws_invalid_argument([&] { (void)vlan_connected(4, links, stp, 4095, 0, 1); }));
    bool threw_range = false;
    try {
        (void)vlan_connected(4, links, stp, 10, 0, 9);
    } catch (const std::out_of_range&) {
        threw_range = true;
    }
    CHECK(threw_range);
}

TEST_CASE(spanning_tree_rejects_invalid_links) {
    const std::vector<SwitchLink> bad_endpoint = {SwitchLink{0, 3, 1000.0, 0, 0}};
    CHECK(throws_invalid_argument([&] { (void)compute_spanning_tree(bad_endpoint, 3); }));

    const std::vector<SwitchLink> bad_vlan = {SwitchLink{0, 1, 1000.0, -1, 0}};
    CHECK(throws_invalid_argument([&] { (void)compute_spanning_tree(bad_vlan, 2); }));

    const std::vector<SwitchLink> bad_cost = {SwitchLink{0, 1, 1000.0, 0, -5}};
    CHECK(throws_invalid_argument([&] { (void)compute_spanning_tree(bad_cost, 2); }));
}
