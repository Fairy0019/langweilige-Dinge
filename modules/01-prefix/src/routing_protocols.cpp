#include "prefix/routing_protocols.hpp"

#include "prefix/binary_heap.hpp"

#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <vector>

namespace prefix {
namespace {

struct DijkstraState {
    double distance = 0.0;
    int hops = 0;
    int node = -1;
};

// Returns true when a has lower priority (is later) than b.
struct DijkstraStateLater {
    bool operator()(const DijkstraState& a, const DijkstraState& b) const noexcept {
        if (a.distance != b.distance) {
            return a.distance > b.distance;
        }
        if (a.hops != b.hops) {
            return a.hops > b.hops;
        }
        return a.node > b.node;
    }
};

void validate_adjacency(const std::vector<std::vector<RouterEdge>>& adjacency) {
    const int count = static_cast<int>(adjacency.size());
    for (const auto& edges : adjacency) {
        for (const RouterEdge& edge : edges) {
            if (edge.to < 0 || edge.to >= count) {
                throw std::invalid_argument("router edge references invalid node");
            }
            if (!std::isfinite(edge.latency_ms) || edge.latency_ms < 0.0) {
                throw std::invalid_argument("router edge latency must be finite and non-negative");
            }
        }
    }
}

} // namespace

const char* routing_protocol_name(RoutingProtocol protocol) {
    switch (protocol) {
    case RoutingProtocol::Ospf:
        return "ospf";
    case RoutingProtocol::Rip:
        return "rip";
    }
    return "unknown";
}

std::vector<std::vector<int>> ospf_next_hops(
    const std::vector<std::vector<RouterEdge>>& adjacency) {
    validate_adjacency(adjacency);
    const int count = static_cast<int>(adjacency.size());
    std::vector<std::vector<int>> result(static_cast<std::size_t>(count),
                                         std::vector<int>(static_cast<std::size_t>(count), -1));
    constexpr double kInfinity = std::numeric_limits<double>::infinity();

    for (int source = 0; source < count; ++source) {
        std::vector<double> distance(static_cast<std::size_t>(count), kInfinity);
        std::vector<int> hops(static_cast<std::size_t>(count), std::numeric_limits<int>::max());
        std::vector<int> first_hop(static_cast<std::size_t>(count), -1);

        BinaryHeap<DijkstraState, DijkstraStateLater> heap;
        distance[static_cast<std::size_t>(source)] = 0.0;
        hops[static_cast<std::size_t>(source)] = 0;
        first_hop[static_cast<std::size_t>(source)] = source;
        heap.push(DijkstraState{0.0, 0, source});

        while (!heap.empty()) {
            const DijkstraState current = heap.pop();
            const auto current_index = static_cast<std::size_t>(current.node);
            if (current.distance > distance[current_index] + 1e-12) {
                continue;
            }
            if (std::fabs(current.distance - distance[current_index]) <= 1e-12 &&
                current.hops > hops[current_index]) {
                continue;
            }

            for (const RouterEdge& edge : adjacency[current_index]) {
                if (edge.to == current.node) {
                    continue; // self-loop never improves a route
                }
                const auto next_index = static_cast<std::size_t>(edge.to);
                const double candidate_distance = current.distance + edge.latency_ms;
                const int candidate_hops = current.hops + 1;
                const bool better_distance = candidate_distance < distance[next_index] - 1e-12;
                const bool tied_distance = std::fabs(candidate_distance - distance[next_index]) <= 1e-12;
                const bool better_hops = tied_distance && candidate_hops < hops[next_index];
                if (!better_distance && !better_hops) {
                    continue;
                }
                distance[next_index] = candidate_distance;
                hops[next_index] = candidate_hops;
                first_hop[next_index] =
                    (current.node == source) ? edge.to : first_hop[current_index];
                heap.push(DijkstraState{candidate_distance, candidate_hops, edge.to});
            }
        }

        for (int target = 0; target < count; ++target) {
            result[static_cast<std::size_t>(source)][static_cast<std::size_t>(target)] =
                first_hop[static_cast<std::size_t>(target)];
        }
    }
    return result;
}

std::vector<std::vector<int>> rip_next_hops(
    const std::vector<std::vector<RouterEdge>>& adjacency, int max_hops) {
    validate_adjacency(adjacency);
    if (max_hops < 0) {
        throw std::invalid_argument("max_hops must be non-negative");
    }
    const int count = static_cast<int>(adjacency.size());
    const int infinity = 1'000'000;
    const auto n = static_cast<std::size_t>(count);

    std::vector<std::vector<int>> distance(n, std::vector<int>(n, infinity));
    std::vector<std::vector<int>> next(n, std::vector<int>(n, -1));
    for (int s = 0; s < count; ++s) {
        distance[static_cast<std::size_t>(s)][static_cast<std::size_t>(s)] = 0;
        next[static_cast<std::size_t>(s)][static_cast<std::size_t>(s)] = s;
        for (const RouterEdge& edge : adjacency[static_cast<std::size_t>(s)]) {
            const auto target = static_cast<std::size_t>(edge.to);
            if (edge.to == s) {
                continue;
            }
            if (distance[static_cast<std::size_t>(s)][target] > 1) {
                distance[static_cast<std::size_t>(s)][target] = 1;
                next[static_cast<std::size_t>(s)][target] = edge.to;
            }
        }
    }

    // Synchronous Bellman-Ford: every round uses the previous round's tables,
    // so the result does not depend on router iteration order.
    for (int round = 0; round < count; ++round) {
        bool changed = false;
        std::vector<std::vector<int>> new_distance = distance;
        std::vector<std::vector<int>> new_next = next;
        for (int s = 0; s < count; ++s) {
            const auto source_index = static_cast<std::size_t>(s);
            for (const RouterEdge& edge : adjacency[source_index]) {
                const int v = edge.to;
                if (v == s) {
                    continue;
                }
                const auto neighbour_index = static_cast<std::size_t>(v);
                for (int t = 0; t < count; ++t) {
                    const auto target_index = static_cast<std::size_t>(t);
                    int candidate_distance = infinity;
                    int candidate_next = -1;
                    if (v == t) {
                        candidate_distance = 1;
                        candidate_next = v;
                    } else if (distance[neighbour_index][target_index] < infinity) {
                        candidate_distance = distance[neighbour_index][target_index] + 1;
                        // From s, the next hop towards t via neighbour v is v itself.
                        candidate_next = v;
                    }
                    if (candidate_distance >= infinity || candidate_next < 0) {
                        continue;
                    }
                    const int current_distance = new_distance[source_index][target_index];
                    const int current_next = new_next[source_index][target_index];
                    const bool better = candidate_distance < current_distance ||
                                        (candidate_distance == current_distance &&
                                         (current_next < 0 || candidate_next < current_next));
                    if (better) {
                        new_distance[source_index][target_index] = candidate_distance;
                        new_next[source_index][target_index] = candidate_next;
                        changed = true;
                    }
                }
            }
        }
        distance.swap(new_distance);
        next.swap(new_next);
        if (!changed) {
            break;
        }
    }

    std::vector<std::vector<int>> result = next;
    for (int s = 0; s < count; ++s) {
        for (int t = 0; t < count; ++t) {
            const auto source_index = static_cast<std::size_t>(s);
            const auto target_index = static_cast<std::size_t>(t);
            if (distance[source_index][target_index] > max_hops) {
                result[source_index][target_index] = -1;
            }
        }
        result[static_cast<std::size_t>(s)][static_cast<std::size_t>(s)] = s;
    }
    return result;
}

} // namespace prefix
