#pragma once

#include <cstddef>
#include <vector>

namespace prefix {

enum class RoutingProtocol { Ospf, Rip };

struct RouterEdge {
    int to = -1;
    double latency_ms = 1.0;
};

[[nodiscard]] const char* routing_protocol_name(RoutingProtocol protocol);

// Link-state (OSPF-like) next-hop matrix on a router graph.
// Entry [s][t] is the first router after s on the shortest path to t
// (minimum total latency, then fewest hops, then lowest node index).
// [s][s] == s; unreachable pairs are -1. The graph is directed; callers
// should add both directions for undirected links.
std::vector<std::vector<int>> ospf_next_hops(
    const std::vector<std::vector<RouterEdge>>& adjacency);

// Distance-vector (RIP-like) next-hop matrix using hop count as metric.
// Runs synchronous Bellman-Ford relaxations until convergence (or n rounds)
// and treats routes longer than max_hops as unreachable (RIP infinity = 16).
// [s][s] == s; direct neighbours are one hop away; unreachable pairs are -1.
std::vector<std::vector<int>> rip_next_hops(
    const std::vector<std::vector<RouterEdge>>& adjacency, int max_hops = 15);

} // namespace prefix
