#pragma once

#include "prefix/ip.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace prefix {

enum class NodeKind { Host, Router };

struct Node {
    int id = -1;
    std::string name;
    NodeKind kind = NodeKind::Host;
    Ipv4 ip = 0; // meaningful for hosts only
};

struct Link {
    int id = -1;
    int a = -1;
    int b = -1;
    double bandwidth_mbps = 100.0;
    double latency_ms = 1.0;
    int queue_capacity = 64;
};

class Topology {
public:
    int add_host(std::string name, Ipv4 ip);
    int add_router(std::string name);
    int add_link(int a, int b, double bandwidth_mbps, double latency_ms, int queue_capacity);

    [[nodiscard]] const std::vector<Node>& nodes() const noexcept { return nodes_; }
    [[nodiscard]] const std::vector<Link>& links() const noexcept { return links_; }
    [[nodiscard]] const Node& node(int id) const;
    [[nodiscard]] const Link& link(int id) const;

    [[nodiscard]] int find_node(std::string_view name) const;
    [[nodiscard]] int find_link(int a, int b) const; // -1 if not connected

    [[nodiscard]] int node_count() const noexcept { return static_cast<int>(nodes_.size()); }
    [[nodiscard]] int link_count() const noexcept { return static_cast<int>(links_.size()); }

private:
    std::vector<Node> nodes_;
    std::vector<Link> links_;
};

} // namespace prefix
