#include "packet_runner/network.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <queue>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace packet_runner {

Ipv4 mask_for_length(std::uint8_t length) {
    if (length == 0) {
        return 0;
    }
    if (length >= 32) {
        return 0xFFFFFFFFu;
    }
    return 0xFFFFFFFFu << (32 - static_cast<int>(length));
}

IpPrefix make_prefix(Ipv4 ip, std::uint8_t length) {
    if (length > 32) {
        throw std::invalid_argument("prefix length must be in [0, 32]");
    }
    return IpPrefix{ip & mask_for_length(length), length};
}

bool prefix_contains_ip(const IpPrefix& prefix, Ipv4 ip) {
    return (ip & mask_for_length(prefix.length)) == prefix.network;
}

std::string format_ipv4(Ipv4 ip) {
    return std::to_string((ip >> 24) & 0xFFu) + "." + std::to_string((ip >> 16) & 0xFFu) + "." +
           std::to_string((ip >> 8) & 0xFFu) + "." + std::to_string(ip & 0xFFu);
}

std::string format_prefix(const IpPrefix& prefix) {
    return format_ipv4(prefix.network) + "/" + std::to_string(prefix.length);
}

void RoutingTrie::insert(const IpPrefix& prefix, int next_hop) {
    if (prefix.length > 32) {
        throw std::invalid_argument("prefix length must be in [0, 32]");
    }
    int current = 0;
    for (int i = 0; i < static_cast<int>(prefix.length); ++i) {
        const int bit = static_cast<int>((prefix.network >> (31 - i)) & 1u);
        int next = nodes_[static_cast<std::size_t>(current)].child[bit];
        if (next < 0) {
            next = static_cast<int>(nodes_.size());
            nodes_.push_back(Node{});
            nodes_[static_cast<std::size_t>(current)].child[bit] = next;
        }
        current = next;
    }
    nodes_[static_cast<std::size_t>(current)].next_hop = next_hop;

    for (RoutingEntry& entry : entries_) {
        if (entry.prefix == prefix) {
            entry.next_hop = next_hop;
            return;
        }
    }
    entries_.push_back(RoutingEntry{prefix, next_hop});
}

int RoutingTrie::longest_match(Ipv4 ip) const {
    int current = 0;
    int best = nodes_[0].next_hop;
    for (int i = 0; i < 32; ++i) {
        const int bit = static_cast<int>((ip >> (31 - i)) & 1u);
        const int next = nodes_[static_cast<std::size_t>(current)].child[bit];
        if (next < 0) {
            break;
        }
        current = next;
        if (nodes_[static_cast<std::size_t>(current)].next_hop >= 0) {
            best = nodes_[static_cast<std::size_t>(current)].next_hop;
        }
    }
    return best;
}

std::vector<RoutingEntry> RoutingTrie::entries() const {
    std::vector<RoutingEntry> sorted = entries_;
    std::sort(sorted.begin(), sorted.end(), [](const RoutingEntry& lhs, const RoutingEntry& rhs) {
        if (lhs.prefix.length != rhs.prefix.length) {
            return lhs.prefix.length > rhs.prefix.length;
        }
        return lhs.prefix.network < rhs.prefix.network;
    });
    return sorted;
}

const Edge* Network::find_edge(int a, int b) const {
    for (const Edge& edge : edges) {
        if ((edge.a == a && edge.b == b) || (edge.a == b && edge.b == a)) {
            return &edge;
        }
    }
    return nullptr;
}

int Network::find_node(const std::string& name) const {
    for (const Node& node : nodes) {
        if (node.name == name) {
            return node.id;
        }
    }
    return -1;
}

int Network::recommended_next_hop(int node) const {
    if (node < 0 || node >= static_cast<int>(nodes.size()) || node == destination) {
        return -1;
    }
    if (node >= 0 && node < static_cast<int>(routing_tables.size()) &&
        !routing_tables[static_cast<std::size_t>(node)].empty()) {
        const int lpm = routing_tables[static_cast<std::size_t>(node)].longest_match(destination_ip);
        if (lpm >= 0) {
            return lpm;
        }
    }
    if (node >= 0 && node < static_cast<int>(best_next.size())) {
        return best_next[static_cast<std::size_t>(node)];
    }
    return -1;
}

std::vector<int> Network::neighbors(int node) const {
    if (node < 0 || node >= static_cast<int>(adjacency.size())) {
        return {};
    }
    return adjacency[static_cast<std::size_t>(node)];
}

int Network::router_count() const noexcept {
    int count = 0;
    for (const Node& node : nodes) {
        if (node.kind == NodeKind::Router) {
            ++count;
        }
    }
    return count;
}

int Network::host_count() const noexcept {
    return static_cast<int>(nodes.size()) - router_count();
}

std::vector<int> bfs_next_hops(const Network& network) {
    const auto count = static_cast<std::size_t>(network.nodes.size());
    std::vector<int> next_hop(count, -1);
    std::vector<int> distance(count, -1);
    if (network.destination < 0 || static_cast<std::size_t>(network.destination) >= count) {
        return next_hop;
    }
    std::queue<int> queue;
    distance[static_cast<std::size_t>(network.destination)] = 0;
    queue.push(network.destination);
    while (!queue.empty()) {
        const int current = queue.front();
        queue.pop();
        for (const int neighbour : network.adjacency[static_cast<std::size_t>(current)]) {
            if (distance[static_cast<std::size_t>(neighbour)] < 0) {
                distance[static_cast<std::size_t>(neighbour)] =
                    distance[static_cast<std::size_t>(current)] + 1;
                next_hop[static_cast<std::size_t>(neighbour)] = current;
                queue.push(neighbour);
            }
        }
    }
    return next_hop;
}

namespace {

Ipv4 make_ip(int third, int fourth) {
    return (static_cast<Ipv4>(10) << 24) | (static_cast<Ipv4>(third) << 8) |
           static_cast<Ipv4>(fourth & 0xFF);
}

} // namespace

Network generate_network(const NetworkOptions& options) {
    if (options.layers < 2 || options.layers > 8) {
        throw std::invalid_argument("layers must be in [2, 8]");
    }
    if (options.extra_edges < 0 || options.extra_edges > 8) {
        throw std::invalid_argument("extra_edges must be in [0, 8]");
    }

    std::mt19937_64 rng(options.seed);
    Network network;
    network.layers = options.layers;
    network.destination_prefix = make_prefix(make_ip(options.layers + 1, 0), 24);

    std::vector<std::vector<int>> layer_nodes(static_cast<std::size_t>(options.layers + 2));

    // Source host (layer 0).
    Node source;
    source.id = 0;
    source.name = "src";
    source.kind = NodeKind::Host;
    source.layer = 0;
    source.ip = make_ip(0, 1);
    network.nodes.push_back(source);
    layer_nodes[0].push_back(0);
    network.source = 0;

    // Routers on layers 1..layers: 2 or 3 per layer.
    int router_number = 1;
    for (int layer = 1; layer <= options.layers; ++layer) {
        const int layer_size = 2 + static_cast<int>(rng() % 2);
        for (int slot = 0; slot < layer_size; ++slot) {
            Node router;
            router.id = static_cast<int>(network.nodes.size());
            router.name = "r" + std::to_string(router_number++);
            router.kind = NodeKind::Router;
            router.layer = layer;
            router.ip = make_ip(layer, slot + 1);
            network.nodes.push_back(router);
            layer_nodes[static_cast<std::size_t>(layer)].push_back(router.id);
        }
    }

    // Destination host (layer layers + 1).
    Node destination;
    destination.id = static_cast<int>(network.nodes.size());
    destination.name = "dst";
    destination.kind = NodeKind::Host;
    destination.layer = options.layers + 1;
    destination.ip = make_ip(options.layers + 1, 10);
    network.nodes.push_back(destination);
    layer_nodes[static_cast<std::size_t>(options.layers + 1)].push_back(destination.id);
    network.destination = destination.id;
    network.destination_ip = destination.ip;

    auto has_edge = [&network](int a, int b) { return network.find_edge(a, b) != nullptr; };
    auto add_edge = [&network, &rng](int a, int b) {
        Edge edge;
        edge.id = static_cast<int>(network.edges.size());
        edge.a = a;
        edge.b = b;
        std::uniform_real_distribution<double> loss_dist(0.0, 0.04);
        std::uniform_real_distribution<double> congestion_dist(0.05, 0.22);
        edge.loss_prob = loss_dist(rng);
        edge.congestion_prob = congestion_dist(rng);
        if (rng() % 5 == 0) {
            edge.loss_prob += 0.04;       // risky link
            edge.congestion_prob += 0.12; // more likely to be delayed
        }
        edge.loss_prob = std::min(edge.loss_prob, 0.12);
        edge.congestion_prob = std::min(edge.congestion_prob, 0.40);
        network.edges.push_back(edge);
    };

    // Forward edges between consecutive layers; every node gets 1-2 forward
    // neighbours and every node in the next layer gets at least one incoming
    // edge, so all routers can reach the destination and are reachable from src.
    for (int layer = 0; layer <= options.layers; ++layer) {
        const std::vector<int>& current_layer = layer_nodes[static_cast<std::size_t>(layer)];
        std::vector<int> next_layer = layer_nodes[static_cast<std::size_t>(layer + 1)];
        for (const int u : current_layer) {
            std::shuffle(next_layer.begin(), next_layer.end(), rng);
            const int wanted = 1 + static_cast<int>(rng() % 2);
            const int take = std::min<int>(wanted, static_cast<int>(next_layer.size()));
            for (int i = 0; i < take; ++i) {
                const int v = next_layer[static_cast<std::size_t>(i)];
                if (!has_edge(u, v)) {
                    add_edge(u, v);
                }
            }
        }
        // Ensure every node in the next layer has at least one incoming edge.
        const std::vector<int>& next_layer_const = layer_nodes[static_cast<std::size_t>(layer + 1)];
        for (const int v : next_layer_const) {
            bool connected = false;
            for (const int u : current_layer) {
                if (has_edge(u, v)) {
                    connected = true;
                    break;
                }
            }
            if (!connected) {
                const int u = current_layer[static_cast<std::size_t>(rng() % current_layer.size())];
                add_edge(u, v);
            }
        }
    }

    // Optional extra edges between routers in the same or adjacent layers.
    std::vector<int> routers;
    for (const Node& node : network.nodes) {
        if (node.kind == NodeKind::Router) {
            routers.push_back(node.id);
        }
    }
    int added_extra = 0;
    for (int attempt = 0; attempt < 200 && added_extra < options.extra_edges; ++attempt) {
        const int a = routers[static_cast<std::size_t>(rng() % routers.size())];
        const int b = routers[static_cast<std::size_t>(rng() % routers.size())];
        if (a == b || has_edge(a, b)) {
            continue;
        }
        const int layer_diff =
            std::abs(network.nodes[static_cast<std::size_t>(a)].layer - network.nodes[static_cast<std::size_t>(b)].layer);
        if (layer_diff > 1) {
            continue;
        }
        add_edge(a, b);
        ++added_extra;
    }

    // Build adjacency lists sorted by node id for deterministic display.
    network.adjacency.assign(network.nodes.size(), {});
    for (const Edge& edge : network.edges) {
        network.adjacency[static_cast<std::size_t>(edge.a)].push_back(edge.b);
        network.adjacency[static_cast<std::size_t>(edge.b)].push_back(edge.a);
    }
    for (auto& list : network.adjacency) {
        std::sort(list.begin(), list.end());
    }

    network.best_next = bfs_next_hops(network);

    // Routing tables for routers: destination /24 (longest match), /8 and /0.
    network.routing_tables.resize(network.nodes.size());
    for (const Node& node : network.nodes) {
        if (node.kind != NodeKind::Router) {
            continue;
        }
        const int best = network.best_next[static_cast<std::size_t>(node.id)];
        if (best < 0) {
            continue;
        }
        std::vector<int> alternatives;
        for (const int neighbour : network.adjacency[static_cast<std::size_t>(node.id)]) {
            if (neighbour != best) {
                alternatives.push_back(neighbour);
            }
        }
        const int other = alternatives.empty()
                              ? best
                              : alternatives[static_cast<std::size_t>(rng() % alternatives.size())];
        const int default_hop = network.adjacency[static_cast<std::size_t>(node.id)]
                                    [static_cast<std::size_t>(
                                        rng() % network.adjacency[static_cast<std::size_t>(node.id)].size())];

        RoutingTrie& table = network.routing_tables[static_cast<std::size_t>(node.id)];
        table.insert(network.destination_prefix, best);
        table.insert(make_prefix(make_ip(0, 0), 8), other);
        table.insert(make_prefix(make_ip(0, 0), 0), default_hop);
    }

    return network;
}

} // namespace packet_runner
