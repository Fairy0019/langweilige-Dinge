#include "prefix/topology.hpp"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace prefix {

int Topology::add_host(std::string name, Ipv4 ip) {
    if (name.empty()) {
        throw std::invalid_argument("node name must not be empty");
    }
    if (find_node(name) >= 0) {
        throw std::invalid_argument("duplicate node name: " + name);
    }
    for (const Node& existing : nodes_) {
        if (existing.kind == NodeKind::Host && existing.ip == ip) {
            throw std::invalid_argument("duplicate host IP: " + format_ipv4(ip));
        }
    }
    const int id = static_cast<int>(nodes_.size());
    nodes_.push_back(Node{id, std::move(name), NodeKind::Host, ip});
    return id;
}

int Topology::add_router(std::string name) {
    if (name.empty()) {
        throw std::invalid_argument("node name must not be empty");
    }
    if (find_node(name) >= 0) {
        throw std::invalid_argument("duplicate node name: " + name);
    }
    const int id = static_cast<int>(nodes_.size());
    nodes_.push_back(Node{id, std::move(name), NodeKind::Router, 0});
    return id;
}

int Topology::add_link(int a, int b, double bandwidth_mbps, double latency_ms, int queue_capacity) {
    if (a < 0 || a >= node_count() || b < 0 || b >= node_count()) {
        throw std::invalid_argument("link references unknown node");
    }
    if (a == b) {
        throw std::invalid_argument("link must connect two different nodes");
    }
    if (!std::isfinite(bandwidth_mbps) || !(bandwidth_mbps > 0.0)) {
        throw std::invalid_argument("link bandwidth must be positive");
    }
    if (!std::isfinite(latency_ms) || !(latency_ms >= 0.0)) {
        throw std::invalid_argument("link latency must be non-negative");
    }
    if (queue_capacity < 1) {
        throw std::invalid_argument("link queue capacity must be at least 1");
    }
    if (find_link(a, b) >= 0) {
        throw std::invalid_argument("duplicate link between nodes");
    }
    const int id = static_cast<int>(links_.size());
    links_.push_back(Link{id, a, b, bandwidth_mbps, latency_ms, queue_capacity});
    return id;
}

const Node& Topology::node(int id) const {
    if (id < 0 || id >= node_count()) {
        throw std::out_of_range("node id out of range");
    }
    return nodes_[static_cast<std::size_t>(id)];
}

const Link& Topology::link(int id) const {
    if (id < 0 || id >= link_count()) {
        throw std::out_of_range("link id out of range");
    }
    return links_[static_cast<std::size_t>(id)];
}

int Topology::find_node(std::string_view name) const {
    for (const Node& n : nodes_) {
        if (n.name == name) {
            return n.id;
        }
    }
    return -1;
}

int Topology::find_link(int a, int b) const {
    for (const Link& l : links_) {
        if ((l.a == a && l.b == b) || (l.a == b && l.b == a)) {
            return l.id;
        }
    }
    return -1;
}

} // namespace prefix
