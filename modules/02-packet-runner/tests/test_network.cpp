#include "test_framework.hpp"

#include "packet_runner/network.hpp"

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

using namespace packet_runner;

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

} // namespace

TEST_CASE(prefix_helpers_and_routing_trie_lpm) {
    CHECK_EQ(mask_for_length(0), 0u);
    CHECK_EQ(mask_for_length(24), 0xFFFFFF00u);
    CHECK_EQ(mask_for_length(32), 0xFFFFFFFFu);
    const IpPrefix p24 = make_prefix(0x0A0005FFu, 24);
    CHECK_EQ(p24.network, 0x0A000500u);
    CHECK_EQ(format_prefix(p24), "10.0.5.0/24");
    CHECK(prefix_contains_ip(p24, 0x0A00050Au));
    CHECK(!prefix_contains_ip(p24, 0x0A00060Au));

    RoutingTrie trie;
    CHECK(trie.empty());
    CHECK_EQ(trie.longest_match(0x0A00050Au), -1);
    trie.insert(make_prefix(0x0A000000u, 8), 5);
    trie.insert(make_prefix(0x0A000500u, 24), 7);
    trie.insert(make_prefix(0u, 0), 3);
    CHECK_EQ(trie.size(), std::size_t{3});
    CHECK_EQ(trie.longest_match(0x0A00050Au), 7); // /24 wins over /8 and /0
    CHECK_EQ(trie.longest_match(0x0A00060Au), 5); // /8
    CHECK_EQ(trie.longest_match(0x08080808u), 3); // default
    const std::vector<RoutingEntry> entries = trie.entries();
    CHECK_EQ(entries.size(), std::size_t{3});
    CHECK_EQ(static_cast<int>(entries[0].prefix.length), 24);
    CHECK_EQ(static_cast<int>(entries[1].prefix.length), 8);
    CHECK_EQ(static_cast<int>(entries[2].prefix.length), 0);

    trie.insert(make_prefix(0x0A000500u, 24), 9);
    CHECK_EQ(trie.size(), std::size_t{3});
    CHECK_EQ(trie.longest_match(0x0A00050Au), 9);
}

TEST_CASE(generated_network_invariants_across_seeds) {
    for (std::uint64_t seed = 1; seed <= 20; ++seed) {
        for (int layers = 2; layers <= 5; ++layers) {
            const Network network = generate_network(NetworkOptions{layers, 2, seed * 100 + layers});
            CHECK(layers == network.layers);
            CHECK_EQ(network.source, 0);
            CHECK_EQ(network.nodes.front().name, std::string("src"));
            CHECK(network.nodes.front().kind == NodeKind::Host);
            CHECK_EQ(network.nodes.back().name, std::string("dst"));
            CHECK(network.nodes.back().kind == NodeKind::Host);
            CHECK_EQ(network.destination, static_cast<int>(network.nodes.size()) - 1);
            CHECK_EQ(network.nodes.back().layer, layers + 1);
            CHECK(prefix_contains_ip(network.destination_prefix, network.destination_ip));
            CHECK_EQ(static_cast<int>(network.destination_prefix.length), 24);
            CHECK(network.router_count() >= layers * 2);
            CHECK_EQ(network.host_count(), 2);

            // No duplicate or self edges; adjacency is symmetric and agrees with the edge list.
            for (const Edge& edge : network.edges) {
                CHECK(edge.a != edge.b);
                CHECK(edge.a >= 0 && edge.b >= 0);
                CHECK(edge.a < static_cast<int>(network.nodes.size()));
                CHECK(edge.b < static_cast<int>(network.nodes.size()));
                CHECK(edge.loss_prob >= 0.0 && edge.loss_prob <= 0.12 + 1e-12);
                CHECK(edge.congestion_prob >= 0.0 && edge.congestion_prob <= 0.40 + 1e-12);
                CHECK(network.find_edge(edge.a, edge.b) == &edge);
            }
            for (std::size_t i = 0; i < network.edges.size(); ++i) {
                for (std::size_t j = i + 1; j < network.edges.size(); ++j) {
                    const Edge& first = network.edges[i];
                    const Edge& second = network.edges[j];
                    const bool same = (first.a == second.a && first.b == second.b) ||
                                      (first.a == second.b && first.b == second.a);
                    CHECK(!same);
                }
            }
            for (const Node& node : network.nodes) {
                for (const int neighbour : network.adjacency[static_cast<std::size_t>(node.id)]) {
                    const std::vector<int>& other = network.adjacency[static_cast<std::size_t>(neighbour)];
                    bool symmetric = false;
                    for (const int back : other) {
                        if (back == node.id) {
                            symmetric = true;
                            break;
                        }
                    }
                    CHECK(symmetric);
                }
            }

            // Every node except dst has a recommended next hop that is a neighbour;
            // following recommendations strictly reaches dst.
            for (const Node& node : network.nodes) {
                if (node.id == network.destination) {
                    CHECK_EQ(network.recommended_next_hop(node.id), -1);
                    continue;
                }
                const int next = network.recommended_next_hop(node.id);
                CHECK(next >= 0);
                const std::vector<int> neighbours = network.neighbors(node.id);
                CHECK(std::find(neighbours.begin(), neighbours.end(), next) != neighbours.end());
                if (node.kind == NodeKind::Router) {
                    const RoutingTrie& table = network.routing_tables[static_cast<std::size_t>(node.id)];
                    CHECK_EQ(table.size(), std::size_t{3});
                    CHECK_EQ(table.longest_match(network.destination_ip), network.best_next[static_cast<std::size_t>(node.id)]);
                }
            }
            int cursor = network.source;
            int steps = 0;
            while (cursor != network.destination && steps < 50) {
                cursor = network.recommended_next_hop(cursor);
                CHECK(cursor >= 0);
                ++steps;
            }
            CHECK_EQ(cursor, network.destination);
            CHECK(steps >= layers + 1);
        }
    }
}

TEST_CASE(network_generation_is_deterministic_and_validates_options) {
    const Network first = generate_network(NetworkOptions{4, 2, 42});
    const Network second = generate_network(NetworkOptions{4, 2, 42});
    CHECK_EQ(first.nodes.size(), second.nodes.size());
    CHECK_EQ(first.edges.size(), second.edges.size());
    for (std::size_t i = 0; i < first.edges.size(); ++i) {
        CHECK_EQ(first.edges[i].a, second.edges[i].a);
        CHECK_EQ(first.edges[i].b, second.edges[i].b);
        CHECK_NEAR(first.edges[i].loss_prob, second.edges[i].loss_prob, 1e-12);
        CHECK_NEAR(first.edges[i].congestion_prob, second.edges[i].congestion_prob, 1e-12);
    }
    for (std::size_t i = 0; i < first.nodes.size(); ++i) {
        CHECK_EQ(first.nodes[i].name, second.nodes[i].name);
        CHECK_EQ(first.nodes[i].layer, second.nodes[i].layer);
        CHECK_EQ(first.routing_tables[i].size(), second.routing_tables[i].size());
    }
    CHECK_EQ(first.recommended_next_hop(first.source), second.recommended_next_hop(second.source));

    CHECK(throws_invalid_argument([] { (void)generate_network(NetworkOptions{1, 2, 1}); }));
    CHECK(throws_invalid_argument([] { (void)generate_network(NetworkOptions{9, 2, 1}); }));
    CHECK(throws_invalid_argument([] { (void)generate_network(NetworkOptions{4, -1, 1}); }));
    CHECK(throws_invalid_argument([] { (void)generate_network(NetworkOptions{4, 9, 1}); }));
}
