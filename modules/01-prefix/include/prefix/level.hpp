#pragma once

#include "prefix/ip.hpp"
#include "prefix/routing_protocols.hpp"
#include "prefix/traffic.hpp"

#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace prefix {

struct SubnetRequest {
    std::string name;
    std::uint64_t required_hosts = 0;
};

struct RouterLinkConfig {
    std::string a;
    std::string b;
    double bandwidth_mbps = 100.0;
    double latency_ms = 1.0;
    int queue_capacity = 64;
};

struct AttachmentConfig {
    std::string subnet;
    std::string router;
    double bandwidth_mbps = 100.0;
    double latency_ms = 1.0;
    int queue_capacity = 32;
};

struct FlowConfig {
    std::string src_subnet;
    std::string dst_subnet;
    double weight = 1.0;
};

// Optional operations section of a level. When enabled, a valid VLSM plan can
// be turned into a runnable scenario (hosts, links, automatically generated
// routing tables and traffic) and scored by simulation.
struct OperationsConfig {
    bool enabled = false;
    std::vector<std::string> routers;
    std::vector<RouterLinkConfig> router_links;
    std::vector<AttachmentConfig> attachments;
    std::vector<FlowConfig> flows;
    RoutingProtocol routing_protocol = RoutingProtocol::Ospf;
    double rate_pps = 1000.0;
    int min_size_bytes = 64;
    int max_size_bytes = 1500;
    ArrivalModel arrival_model = ArrivalModel::Poisson;
    MmppConfig mmpp;
    double target_p95_ms = 20.0;
    std::uint64_t default_packets = 1000;
    std::uint64_t default_seed = 42;
};

struct Level {
    std::string name;
    IpPrefix base_block;
    std::vector<SubnetRequest> requests;
    OperationsConfig operations;
};

class LevelError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Line-based level format:
//   name <text>
//   base <cidr>
//   subnet <name> <required_hosts>
//
// Optional operations section (all nodes must be declared before use):
//   router <name>
//   routerlink <a> <b> <bandwidth_mbps> <latency_ms> <queue_capacity>
//   attach <subnet> <router> <bandwidth_mbps> <latency_ms> <queue_capacity>
//   flow <src_subnet> <dst_subnet> <weight>
//   routing ospf | routing rip           (default ospf: latency metric; rip: hop count)
//   rate <packets_per_second>            (Poisson arrival rate)
//   arrivals poisson | arrivals mmpp <low_pps> <high_pps> <q_low_to_high> <q_high_to_low> <low|high>
//   size <min_bytes> <max_bytes>
//   target_p95 <milliseconds>
//   packets <default_packets>
//   seed <default_seed>
//
// '#' starts a comment. Base block must be /30 or larger.
Level parse_level(std::string_view text);
Level load_level_file(const std::string& path);
const std::string& default_level_text();

} // namespace prefix
