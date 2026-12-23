#pragma once

#include "prefix/ip.hpp"
#include "prefix/topology.hpp"
#include "prefix/traffic.hpp"

#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace prefix {

struct RouteConfig {
    int router = -1;
    IpPrefix prefix;
    int next_hop = -1;
};

struct Scenario {
    std::string name;
    Topology topology;
    std::vector<RouteConfig> routes;
    TrafficProfile traffic;
};

class ScenarioError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Line-based scenario format:
//   name <text>
//   host <name> <ipv4>
//   router <name>
//   link <a> <b> <bandwidth_mbps> <latency_ms> <queue_capacity>
//   route <router> <prefix> <next_hop>
//   rate <packets_per_second>
//   source <host> <weight>
//   dest <host> <weight>
//   size <min_bytes> <max_bytes>
// '#' starts a comment. Nodes must be declared before they are referenced.
Scenario parse_scenario(std::string_view text);
Scenario load_scenario_file(const std::string& path);
const std::string& default_scenario_text();

} // namespace prefix
