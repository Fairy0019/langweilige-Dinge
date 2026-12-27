#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace packet_runner {

using Ipv4 = std::uint32_t;

struct IpPrefix {
    Ipv4 network = 0;
    std::uint8_t length = 0;

    friend bool operator==(const IpPrefix&, const IpPrefix&) = default;
};

Ipv4 mask_for_length(std::uint8_t length);
IpPrefix make_prefix(Ipv4 ip, std::uint8_t length);
bool prefix_contains_ip(const IpPrefix& prefix, Ipv4 ip);
std::string format_ipv4(Ipv4 ip);
std::string format_prefix(const IpPrefix& prefix);

enum class NodeKind { Host, Router };

struct Node {
    int id = -1;
    std::string name;
    NodeKind kind = NodeKind::Router;
    Ipv4 ip = 0;
    int layer = 0;
};

struct Edge {
    int id = -1;
    int a = -1;
    int b = -1;
    double loss_prob = 0.0;
    double congestion_prob = 0.0;
};

struct RoutingEntry {
    IpPrefix prefix;
    int next_hop = -1;
};

// Binary prefix trie used by every router: destination prefixes -> next hop.
class RoutingTrie {
public:
    void insert(const IpPrefix& prefix, int next_hop);
    [[nodiscard]] int longest_match(Ipv4 ip) const;
    [[nodiscard]] std::vector<RoutingEntry> entries() const;
    [[nodiscard]] std::size_t size() const noexcept { return entries_.size(); }
    [[nodiscard]] bool empty() const noexcept { return entries_.empty(); }

private:
    struct Node {
        int child[2] = {-1, -1};
        int next_hop = -1;
    };

    std::vector<Node> nodes_{Node{}};
    std::vector<RoutingEntry> entries_;
};

struct NetworkOptions {
    int layers = 4;      // router layers 1..layers; source layer 0, destination layer layers+1
    int extra_edges = 2; // extra links within/adjacent layers
    std::uint64_t seed = 42;
};

struct Network {
    int layers = 4;
    int source = 0;
    int destination = -1;
    Ipv4 destination_ip = 0;
    IpPrefix destination_prefix; // /24 covering destination_ip
    std::vector<Node> nodes;
    std::vector<Edge> edges;
    std::vector<std::vector<int>> adjacency; // node id -> neighbour node ids
    std::vector<int> best_next;               // BFS next hop toward destination (-1 at destination)
    std::vector<RoutingTrie> routing_tables;  // indexed by node id; hosts have empty tables

    [[nodiscard]] const Edge* find_edge(int a, int b) const;
    [[nodiscard]] int find_node(const std::string& name) const;
    [[nodiscard]] int recommended_next_hop(int node) const;
    [[nodiscard]] std::vector<int> neighbors(int node) const;
    [[nodiscard]] int router_count() const noexcept;
    [[nodiscard]] int host_count() const noexcept;
};

// BFS from the destination: result[node] = next hop toward destination (-1 if unreachable).
std::vector<int> bfs_next_hops(const Network& network);

// Generates a connected layered network with 2-3 routers per layer, forward
// links between consecutive layers, optional extra links and per-router
// prefix tries. Fully deterministic for a given seed.
Network generate_network(const NetworkOptions& options);

} // namespace packet_runner
