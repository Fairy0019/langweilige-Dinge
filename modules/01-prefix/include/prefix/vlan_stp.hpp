#pragma once

#include <cstddef>
#include <stdexcept>
#include <vector>

namespace prefix {

// Disjoint-set union (union-find) with path compression and union by rank.
class DisjointSet {
public:
    explicit DisjointSet(std::size_t count);

    int find(int x);
    bool unite(int a, int b);
    bool connected(int a, int b);

    [[nodiscard]] std::size_t components() const noexcept { return components_; }
    [[nodiscard]] std::size_t size() const noexcept { return parent_.size(); }

private:
    std::vector<int> parent_;
    std::vector<int> rank_;
    std::size_t components_ = 0;
};

// Rough 802.1D spanning-tree cost from link bandwidth (Mbps):
// >= 10 Gbps -> 2, >= 1 Gbps -> 4, >= 100 Mbps -> 19, >= 10 Mbps -> 100, else 250.
int stp_cost(double bandwidth_mbps);

struct SwitchLink {
    int a = -1;
    int b = -1;
    double bandwidth_mbps = 1000.0;
    int vlan = 0; // 0 = trunk (carries every VLAN), > 0 = access VLAN
    int cost = 0; // 0 = derive from bandwidth via stp_cost()
};

// Cost used by STP: explicit positive `cost`, otherwise stp_cost(bandwidth).
int effective_link_cost(const SwitchLink& link);

struct StpResult {
    std::vector<int> forwarding; // link indices selected by the spanning tree
    std::vector<int> blocked;    // redundant link indices blocked to break loops
    int total_cost = 0;
};

// Kruskal spanning forest over switches, ordered by (cost, input index).
// Links that would close a cycle are blocked.
StpResult compute_spanning_tree(const std::vector<SwitchLink>& links, std::size_t switch_count);

// VLAN reachability on the STP forwarding topology. Only forwarding links
// carrying `vlan` (trunk vlan == 0, or access link with matching vlan) are
// usable. vlan must be >= 1.
bool vlan_connected(std::size_t switch_count, const std::vector<SwitchLink>& links,
                    const StpResult& stp, int vlan, int from_switch, int to_switch);

} // namespace prefix
