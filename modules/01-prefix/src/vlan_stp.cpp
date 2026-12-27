#include "prefix/vlan_stp.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace prefix {

DisjointSet::DisjointSet(std::size_t count)
    : parent_(count), rank_(count, 0), components_(count) {
    for (std::size_t i = 0; i < count; ++i) {
        parent_[i] = static_cast<int>(i);
    }
}

int DisjointSet::find(int x) {
    if (x < 0 || static_cast<std::size_t>(x) >= parent_.size()) {
        throw std::out_of_range("DisjointSet::find: index out of range");
    }
    int root = x;
    while (parent_[static_cast<std::size_t>(root)] != root) {
        root = parent_[static_cast<std::size_t>(root)];
    }
    while (parent_[static_cast<std::size_t>(x)] != x) {
        const int next = parent_[static_cast<std::size_t>(x)];
        parent_[static_cast<std::size_t>(x)] = root;
        x = next;
    }
    return root;
}

bool DisjointSet::unite(int a, int b) {
    int root_a = find(a);
    int root_b = find(b);
    if (root_a == root_b) {
        return false;
    }
    const auto index_a = static_cast<std::size_t>(root_a);
    const auto index_b = static_cast<std::size_t>(root_b);
    if (rank_[index_a] < rank_[index_b]) {
        std::swap(root_a, root_b);
    }
    const auto new_a = static_cast<std::size_t>(root_a);
    const auto new_b = static_cast<std::size_t>(root_b);
    parent_[new_b] = root_a;
    if (rank_[new_a] == rank_[new_b]) {
        ++rank_[new_a];
    }
    --components_;
    return true;
}

bool DisjointSet::connected(int a, int b) {
    return find(a) == find(b);
}

int stp_cost(double bandwidth_mbps) {
    if (!std::isfinite(bandwidth_mbps) || !(bandwidth_mbps > 0.0)) {
        throw std::invalid_argument("bandwidth must be finite and positive");
    }
    if (bandwidth_mbps >= 10000.0) {
        return 2;
    }
    if (bandwidth_mbps >= 1000.0) {
        return 4;
    }
    if (bandwidth_mbps >= 100.0) {
        return 19;
    }
    if (bandwidth_mbps >= 10.0) {
        return 100;
    }
    return 250;
}

int effective_link_cost(const SwitchLink& link) {
    if (link.cost < 0) {
        throw std::invalid_argument("link cost must be non-negative");
    }
    if (link.cost > 0) {
        return link.cost;
    }
    return stp_cost(link.bandwidth_mbps);
}

StpResult compute_spanning_tree(const std::vector<SwitchLink>& links, std::size_t switch_count) {
    for (const SwitchLink& link : links) {
        if (link.a < 0 || link.b < 0 || static_cast<std::size_t>(link.a) >= switch_count ||
            static_cast<std::size_t>(link.b) >= switch_count) {
            throw std::invalid_argument("switch link references invalid switch");
        }
        if (link.vlan < 0) {
            throw std::invalid_argument("link vlan must be non-negative");
        }
        (void)effective_link_cost(link); // validates cost / bandwidth
    }

    std::vector<std::size_t> order(links.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::sort(order.begin(), order.end(), [&links](std::size_t lhs, std::size_t rhs) {
        const int cost_lhs = effective_link_cost(links[lhs]);
        const int cost_rhs = effective_link_cost(links[rhs]);
        if (cost_lhs != cost_rhs) {
            return cost_lhs < cost_rhs;
        }
        return lhs < rhs;
    });

    DisjointSet sets(switch_count);
    StpResult result;
    for (const std::size_t index : order) {
        const SwitchLink& link = links[index];
        if (sets.unite(link.a, link.b)) {
            result.forwarding.push_back(static_cast<int>(index));
            result.total_cost += effective_link_cost(link);
        } else {
            result.blocked.push_back(static_cast<int>(index));
        }
    }
    std::sort(result.forwarding.begin(), result.forwarding.end());
    std::sort(result.blocked.begin(), result.blocked.end());
    return result;
}

bool vlan_connected(std::size_t switch_count, const std::vector<SwitchLink>& links,
                    const StpResult& stp, int vlan, int from_switch, int to_switch) {
    if (vlan <= 0 || vlan > 4094) {
        throw std::invalid_argument("vlan must be in [1, 4094]");
    }
    if (from_switch < 0 || to_switch < 0 || static_cast<std::size_t>(from_switch) >= switch_count ||
        static_cast<std::size_t>(to_switch) >= switch_count) {
        throw std::out_of_range("vlan_connected: switch index out of range");
    }
    if (from_switch == to_switch) {
        return true;
    }

    std::vector<std::vector<int>> adjacency(switch_count);
    for (const int index : stp.forwarding) {
        if (index < 0 || static_cast<std::size_t>(index) >= links.size()) {
            throw std::invalid_argument("stp result references invalid link");
        }
        const SwitchLink& link = links[static_cast<std::size_t>(index)];
        if (link.vlan != 0 && link.vlan != vlan) {
            continue; // link does not carry this VLAN
        }
        adjacency[static_cast<std::size_t>(link.a)].push_back(link.b);
        adjacency[static_cast<std::size_t>(link.b)].push_back(link.a);
    }

    std::vector<bool> visited(switch_count, false);
    std::vector<int> stack;
    stack.push_back(from_switch);
    visited[static_cast<std::size_t>(from_switch)] = true;
    while (!stack.empty()) {
        const int current = stack.back();
        stack.pop_back();
        if (current == to_switch) {
            return true;
        }
        for (const int next : adjacency[static_cast<std::size_t>(current)]) {
            if (!visited[static_cast<std::size_t>(next)]) {
                visited[static_cast<std::size_t>(next)] = true;
                stack.push_back(next);
            }
        }
    }
    return false;
}

} // namespace prefix
