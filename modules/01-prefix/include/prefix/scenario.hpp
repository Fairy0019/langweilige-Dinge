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

struct AclRule {
    int router = -1;
    bool permit = true;
    IpPrefix prefix;
};

// Static destination NAT: packets arriving at `router` with destination
// `public_ip` are rewritten to `inside_host`.
struct NatRule {
    int router = -1;
    Ipv4 public_ip = 0;
    int inside_host = -1;
};

struct Scenario {
    std::string name;
    Topology topology;
    std::vector<RouteConfig> routes;
    std::vector<AclRule> acls; // per-router rules, first match wins, default permit
    std::vector<NatRule> nats; // destination NAT table entries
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
//   acl <router> <permit|deny> <destination_prefix>
//   nat <router> <public_ip> <inside_host>
//   rate <packets_per_second>
//   source <host> <weight>
//   dest <host> <weight>
//   size <min_bytes> <max_bytes>
// '#' starts a comment. Nodes must be declared before they are referenced.
Scenario parse_scenario(std::string_view text);
Scenario load_scenario_file(const std::string& path);
const std::string& default_scenario_text();

} // namespace prefix
