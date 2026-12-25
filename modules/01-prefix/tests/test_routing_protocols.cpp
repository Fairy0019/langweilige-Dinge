#include "test_framework.hpp"

#include "prefix/routing_protocols.hpp"

#include <stdexcept>
#include <string>
#include <vector>

using namespace prefix;

namespace {

using Adjacency = std::vector<std::vector<RouterEdge>>;

Adjacency chain_adjacency(int nodes, double latency_ms = 1.0) {
    Adjacency adjacency(static_cast<std::size_t>(nodes));
    for (int i = 0; i + 1 < nodes; ++i) {
        adjacency[static_cast<std::size_t>(i)].push_back(RouterEdge{i + 1, latency_ms});
        adjacency[static_cast<std::size_t>(i + 1)].push_back(RouterEdge{i, latency_ms});
    }
    return adjacency;
}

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

} // namespace

TEST_CASE(routing_protocol_names) {
    CHECK(std::string(routing_protocol_name(RoutingProtocol::Ospf)) == "ospf");
    CHECK(std::string(routing_protocol_name(RoutingProtocol::Rip)) == "rip");
}

TEST_CASE(ospf_chooses_latency_while_rip_chooses_hops) {
    // 0 --1ms-- 1 --1ms-- 2, plus direct 0 --10ms-- 2.
    Adjacency adjacency(3);
    adjacency[0].push_back(RouterEdge{1, 1.0});
    adjacency[1].push_back(RouterEdge{0, 1.0});
    adjacency[1].push_back(RouterEdge{2, 1.0});
    adjacency[2].push_back(RouterEdge{1, 1.0});
    adjacency[0].push_back(RouterEdge{2, 10.0});
    adjacency[2].push_back(RouterEdge{0, 10.0});

    const auto ospf = ospf_next_hops(adjacency);
    CHECK_EQ(ospf[0][0], 0);
    CHECK_EQ(ospf[0][1], 1);
    CHECK_EQ(ospf[0][2], 1); // via 1: 2 ms beats direct 10 ms
    CHECK_EQ(ospf[1][0], 0);
    CHECK_EQ(ospf[1][2], 2);
    CHECK_EQ(ospf[2][0], 1);

    const auto rip = rip_next_hops(adjacency);
    CHECK_EQ(rip[0][0], 0);
    CHECK_EQ(rip[0][1], 1);
    CHECK_EQ(rip[0][2], 2); // direct: 1 hop beats 2 hops
    CHECK_EQ(rip[1][0], 0);
    CHECK_EQ(rip[1][2], 2);
    CHECK_EQ(rip[2][0], 0);
}

TEST_CASE(ospf_tie_breaks_equal_latency_by_lowest_next_hop) {
    // Two equal 2-hop paths 0-1-3 and 0-2-3; next hop 1 wins the tie.
    Adjacency adjacency(4);
    adjacency[0].push_back(RouterEdge{1, 1.0});
    adjacency[1].push_back(RouterEdge{0, 1.0});
    adjacency[0].push_back(RouterEdge{2, 1.0});
    adjacency[2].push_back(RouterEdge{0, 1.0});
    adjacency[1].push_back(RouterEdge{3, 1.0});
    adjacency[3].push_back(RouterEdge{1, 1.0});
    adjacency[2].push_back(RouterEdge{3, 1.0});
    adjacency[3].push_back(RouterEdge{2, 1.0});

    const auto ospf = ospf_next_hops(adjacency);
    CHECK_EQ(ospf[0][3], 1);
    CHECK_EQ(ospf[3][0], 1);
}

TEST_CASE(rip_converges_on_chains_and_respects_max_hops) {
    const Adjacency chain = chain_adjacency(18);
    const auto rip = rip_next_hops(chain); // default max_hops = 15
    CHECK_EQ(rip[0][0], 0);
    CHECK_EQ(rip[0][1], 1);
    CHECK_EQ(rip[0][15], 1);
    CHECK_EQ(rip[0][16], -1); // 16 hops is RIP infinity
    CHECK_EQ(rip[0][17], -1);
    CHECK_EQ(rip[17][0], -1);
    CHECK_EQ(rip[17][1], -1);
    CHECK_EQ(rip[17][2], 16); // 15 hops: 17 -> 16 -> ... -> 2

    const auto rip_wide = rip_next_hops(chain, 20);
    CHECK_EQ(rip_wide[0][17], 1);
    CHECK_EQ(rip_wide[17][0], 16);

    const auto rip_zero = rip_next_hops(chain, 0);
    CHECK_EQ(rip_zero[0][0], 0);
    CHECK_EQ(rip_zero[0][1], -1);
}

TEST_CASE(routing_protocols_handle_unreachable_and_invalid_input) {
    Adjacency adjacency(4);
    adjacency[0].push_back(RouterEdge{1, 1.0});
    adjacency[1].push_back(RouterEdge{0, 1.0});
    // Node 3 is isolated.

    const auto ospf = ospf_next_hops(adjacency);
    CHECK_EQ(ospf[0][1], 1);
    CHECK_EQ(ospf[0][3], -1);
    CHECK_EQ(ospf[3][0], -1);
    CHECK_EQ(ospf[3][3], 3);

    const auto rip = rip_next_hops(adjacency);
    CHECK_EQ(rip[0][1], 1);
    CHECK_EQ(rip[0][3], -1);
    CHECK_EQ(rip[3][0], -1);
    CHECK_EQ(rip[3][3], 3);

    Adjacency bad_target(1);
    bad_target[0].push_back(RouterEdge{5, 1.0});
    CHECK(throws_invalid_argument([&] { (void)ospf_next_hops(bad_target); }));
    CHECK(throws_invalid_argument([&] { (void)rip_next_hops(bad_target); }));

    Adjacency bad_latency(1);
    bad_latency[0].push_back(RouterEdge{0, -1.0});
    CHECK(throws_invalid_argument([&] { (void)ospf_next_hops(bad_latency); }));

    CHECK(throws_invalid_argument([&] { (void)rip_next_hops(Adjacency{}, -1); }));
}
