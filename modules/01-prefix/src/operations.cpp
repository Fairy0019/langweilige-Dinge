#include "prefix/operations.hpp"

#include "prefix/binary_heap.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace prefix {
namespace {

Ipv4 host_ip_for(const IpPrefix& prefix) {
    if (prefix.length >= 31) {
        // /31: both addresses are usable (RFC 3021); /32: the address itself.
        return prefix.network;
    }
    return prefix.network + 1;
}

int find_request_index(const Level& level, const std::string& name) {
    for (std::size_t i = 0; i < level.requests.size(); ++i) {
        if (level.requests[i].name == name) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int find_router_index(const OperationsConfig& ops, const std::string& name) {
    for (std::size_t i = 0; i < ops.routers.size(); ++i) {
        if (ops.routers[i] == name) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

const Allocation* find_allocation(const std::vector<Allocation>& allocations, const std::string& subnet) {
    for (const Allocation& allocation : allocations) {
        if (allocation.subnet == subnet) {
            return &allocation;
        }
    }
    return nullptr;
}

struct DijkstraState {
    double distance = 0.0;
    int hops = 0;
    int node = -1;
};

// Returns true when a has lower priority (is later) than b: min-heap by
// (distance, hops, node index).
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

struct ShortestPaths {
    std::vector<double> distance;
    std::vector<int> hops;
    std::vector<int> first_hop;
};

ShortestPaths dijkstra(const std::vector<std::vector<std::pair<int, double>>>& adjacency, int source) {
    constexpr double kInfinity = std::numeric_limits<double>::infinity();
    const std::size_t count = adjacency.size();
    ShortestPaths result;
    result.distance.assign(count, kInfinity);
    result.hops.assign(count, std::numeric_limits<int>::max());
    result.first_hop.assign(count, -1);

    BinaryHeap<DijkstraState, DijkstraStateLater> heap;
    result.distance[static_cast<std::size_t>(source)] = 0.0;
    result.hops[static_cast<std::size_t>(source)] = 0;
    heap.push(DijkstraState{0.0, 0, source});

    while (!heap.empty()) {
        const DijkstraState current = heap.pop();
        const auto current_index = static_cast<std::size_t>(current.node);
        if (current.distance > result.distance[current_index] + 1e-12) {
            continue;
        }
        if (std::fabs(current.distance - result.distance[current_index]) <= 1e-12 &&
            current.hops > result.hops[current_index]) {
            continue;
        }

        for (const auto& edge : adjacency[current_index]) {
            const int next = edge.first;
            const double candidate_distance = current.distance + edge.second;
            const int candidate_hops = current.hops + 1;
            const auto next_index = static_cast<std::size_t>(next);
            const bool better_distance = candidate_distance < result.distance[next_index] - 1e-12;
            const bool tied_distance =
                std::fabs(candidate_distance - result.distance[next_index]) <= 1e-12;
            const bool better_hops = tied_distance && candidate_hops < result.hops[next_index];
            if (!better_distance && !better_hops) {
                continue;
            }
            result.distance[next_index] = candidate_distance;
            result.hops[next_index] = candidate_hops;
            result.first_hop[next_index] = (current.node == source) ? next : result.first_hop[current_index];
            heap.push(DijkstraState{candidate_distance, candidate_hops, next});
        }
    }
    return result;
}

} // namespace

Scenario build_operations_scenario(const Level& level, const std::vector<Allocation>& allocations) {
    if (!level.operations.enabled) {
        throw OperationsError("level has no operations config");
    }
    const PlanValidation validation = validate_plan(level, allocations);
    if (!validation.valid) {
        std::string message = "plan is not valid:";
        for (const std::string& error : validation.errors) {
            message += "\n  - " + error;
        }
        throw OperationsError(message);
    }

    const OperationsConfig& ops = level.operations;
    Scenario scenario;
    scenario.name = level.name;
    Topology& topology = scenario.topology;

    const std::size_t router_count = ops.routers.size();
    if (router_count == 0) {
        throw OperationsError("operations config requires at least one router");
    }

    std::vector<int> router_nodes(router_count, -1);
    for (std::size_t i = 0; i < router_count; ++i) {
        router_nodes[i] = topology.add_router(ops.routers[i]);
    }

    std::vector<int> host_nodes(level.requests.size(), -1);
    std::vector<IpPrefix> subnet_prefixes(level.requests.size());
    for (std::size_t i = 0; i < level.requests.size(); ++i) {
        const Allocation* allocation = find_allocation(allocations, level.requests[i].name);
        if (allocation == nullptr) {
            throw OperationsError("missing allocation for subnet: " + level.requests[i].name);
        }
        subnet_prefixes[i] = allocation->prefix;
        host_nodes[i] = topology.add_host(level.requests[i].name, host_ip_for(allocation->prefix));
    }

    std::vector<std::vector<std::pair<int, double>>> adjacency(router_count);
    for (const RouterLinkConfig& link : ops.router_links) {
        const int a = find_router_index(ops, link.a);
        const int b = find_router_index(ops, link.b);
        if (a < 0 || b < 0) {
            throw OperationsError("routerlink references unknown router");
        }
        topology.add_link(router_nodes[static_cast<std::size_t>(a)],
                          router_nodes[static_cast<std::size_t>(b)], link.bandwidth_mbps,
                          link.latency_ms, link.queue_capacity);
        adjacency[static_cast<std::size_t>(a)].push_back({b, link.latency_ms});
        adjacency[static_cast<std::size_t>(b)].push_back({a, link.latency_ms});
    }

    std::vector<int> attached_router(level.requests.size(), -1);
    for (const AttachmentConfig& attachment : ops.attachments) {
        const int subnet_index = find_request_index(level, attachment.subnet);
        const int router_index = find_router_index(ops, attachment.router);
        if (subnet_index < 0) {
            throw OperationsError("attach references unknown subnet: " + attachment.subnet);
        }
        if (router_index < 0) {
            throw OperationsError("attach references unknown router: " + attachment.router);
        }
        const auto subnet_slot = static_cast<std::size_t>(subnet_index);
        if (attached_router[subnet_slot] >= 0) {
            throw OperationsError("duplicate attach for subnet: " + attachment.subnet);
        }
        attached_router[subnet_slot] = router_index;
        topology.add_link(router_nodes[static_cast<std::size_t>(router_index)], host_nodes[subnet_slot],
                          attachment.bandwidth_mbps, attachment.latency_ms, attachment.queue_capacity);
    }
    for (std::size_t i = 0; i < level.requests.size(); ++i) {
        if (attached_router[i] < 0) {
            throw OperationsError("subnet is not attached to any router: " + level.requests[i].name);
        }
    }

    // Destination-based routing: every router learns the shortest path to the
    // router each subnet is attached to. A subnet attached to the local router
    // is reached directly through its host link.
    for (std::size_t source = 0; source < router_count; ++source) {
        const ShortestPaths paths = dijkstra(adjacency, static_cast<int>(source));
        for (std::size_t subnet = 0; subnet < level.requests.size(); ++subnet) {
            const int attachment_router = attached_router[subnet];
            int next_hop_node = -1;
            if (attachment_router == static_cast<int>(source)) {
                next_hop_node = host_nodes[subnet];
            } else {
                const auto target = static_cast<std::size_t>(attachment_router);
                // first_hop[source] is -1; first_hop[target] is the first
                // router on the path from source to target.
                if (std::isfinite(paths.distance[target]) && paths.first_hop[target] >= 0) {
                    next_hop_node = router_nodes[static_cast<std::size_t>(paths.first_hop[target])];
                }
            }
            if (next_hop_node >= 0) {
                scenario.routes.push_back(RouteConfig{router_nodes[source], subnet_prefixes[subnet], next_hop_node});
            }
        }
    }

    TrafficProfile& traffic = scenario.traffic;
    traffic.rate_pps = ops.rate_pps;
    traffic.min_size_bytes = ops.min_size_bytes;
    traffic.max_size_bytes = ops.max_size_bytes;
    traffic.arrival_model = ops.arrival_model;
    traffic.mmpp = ops.mmpp;

    if (ops.flows.empty()) {
        throw OperationsError("operations config requires at least one flow");
    }
    for (const FlowConfig& flow : ops.flows) {
        const int source = find_request_index(level, flow.src_subnet);
        const int destination = find_request_index(level, flow.dst_subnet);
        if (source < 0 || destination < 0) {
            throw OperationsError("flow references unknown subnet");
        }
        if (source == destination) {
            throw OperationsError("flow source and destination subnet must differ");
        }
        if (!std::isfinite(flow.weight) || !(flow.weight > 0.0)) {
            throw OperationsError("flow weight must be positive");
        }
        traffic.flows.push_back(TrafficFlow{host_nodes[static_cast<std::size_t>(source)],
                                           host_nodes[static_cast<std::size_t>(destination)], flow.weight});
    }

    return scenario;
}

OperationsReport evaluate_operations(const Level& level, const std::vector<Allocation>& allocations,
                                     const OperationsOptions& options) {
    OperationsReport report;
    report.plan_score = score_plan(level, allocations);
    if (!report.plan_score.valid) {
        report.errors = report.plan_score.errors;
        return report;
    }
    if (!level.operations.enabled) {
        report.errors.push_back("level has no operations config");
        return report;
    }

    Scenario scenario;
    try {
        scenario = build_operations_scenario(level, allocations);
    } catch (const std::exception& e) {
        report.errors.push_back(e.what());
        return report;
    }

    report.valid_plan = true;
    report.host_count = level.requests.size();
    report.router_count = level.operations.routers.size();
    report.route_count = scenario.routes.size();
    report.target_p95_ms = level.operations.target_p95_ms;
    report.arrival_model = scenario.traffic.arrival_model;
    report.mmpp = scenario.traffic.mmpp;

    SimulationOptions simulation_options;
    simulation_options.packets = options.packets.value_or(level.operations.default_packets);
    simulation_options.seed = options.seed.value_or(level.operations.default_seed);
    simulation_options.rate_override_pps = options.rate_override_pps.value_or(0.0);
    report.packets = simulation_options.packets;
    report.seed = simulation_options.seed;
    report.rate_pps = simulation_options.rate_override_pps > 0.0 ? simulation_options.rate_override_pps
                                                                 : scenario.traffic.rate_pps;
    report.target_p95_ms = level.operations.target_p95_ms;

    try {
        report.simulation = run_simulation(scenario, simulation_options);
    } catch (const std::exception& e) {
        report.valid_plan = false;
        report.errors.push_back(e.what());
        return report;
    }

    const Stats& stats = report.simulation.stats;
    double latency_factor = 0.0;
    if (stats.delivered > 0) {
        const double p95 = stats.percentile_latency_ms(95.0);
        latency_factor = p95 <= report.target_p95_ms ? 1.0 : report.target_p95_ms / p95;
        latency_factor = std::clamp(latency_factor, 0.0, 1.0);
    }
    report.operations_score = 100.0 * stats.delivery_rate() * latency_factor;
    report.total_score = 0.4 * static_cast<double>(report.plan_score.score) + 0.6 * report.operations_score;

    if (report.plan_score.stars == 3 && report.total_score >= 90.0) {
        report.stars = 3;
    } else if (report.plan_score.stars >= 2 && report.total_score >= 70.0) {
        report.stars = 2;
    } else {
        report.stars = 1;
    }
    return report;
}

std::string format_operations_report(const OperationsReport& report) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(1);
    if (!report.valid_plan) {
        out << "Operations : not available\n";
        for (const std::string& error : report.errors) {
            out << "  - " << error << "\n";
        }
        return out.str();
    }
    out << "== Operations ==\n";
    out << "Network    : " << report.router_count << " routers, " << report.host_count << " hosts, "
        << report.route_count << " routes\n";
    out << "Packets    : " << report.packets << " (seed=" << report.seed;
    if (report.arrival_model == ArrivalModel::Poisson) {
        out << ", rate=" << report.rate_pps << " pps";
    } else {
        out << ", arrivals=mmpp(" << report.mmpp.low_rate_pps << ".." << report.mmpp.high_rate_pps << " pps)";
    }
    out << ")\n";
    out << format_stats(report.simulation.stats);
    out << "Target p95 : " << report.target_p95_ms << " ms\n";
    out << "Ops score  : " << report.operations_score << "/100 (delivery rate * latency factor)\n";
    out << "Plan score : " << report.plan_score.score << "/100 (" << report.plan_score.stars
        << "/3 planning stars)\n";
    out << "Total      : " << report.total_score << "/100  ";
    for (int i = 0; i < 3; ++i) {
        out << (i < report.stars ? "*" : "-");
    }
    out << " (" << report.stars << "/3 stars)\n";
    return out.str();
}

} // namespace prefix
