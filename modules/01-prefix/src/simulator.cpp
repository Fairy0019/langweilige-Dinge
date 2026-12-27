#include "prefix/simulator.hpp"

#include "prefix/binary_heap.hpp"
#include "prefix/ring_buffer.hpp"
#include "prefix/routing.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace prefix {
namespace {

constexpr int kInitialTtl = 64;

struct Packet {
    int src = -1;
    int dst = -1;
    int size_bytes = 0;
    int ttl = kInitialTtl;
    int hops = 0;
    double created_ms = 0.0;
};

enum class EventType { Arrival, TxComplete, Propagate };

struct Event {
    double time_ms = 0.0;
    std::uint64_t seq = 0;
    EventType type = EventType::Arrival;
    int packet_id = -1;
    int link_id = -1;
    int from_node = -1;
    int to_node = -1;
};

// Returns true when a has lower priority (happens later) than b.
struct EventLater {
    bool operator()(const Event& a, const Event& b) const noexcept {
        if (a.time_ms != b.time_ms) {
            return a.time_ms > b.time_ms;
        }
        return a.seq > b.seq;
    }
};

struct LinkDir {
    explicit LinkDir(std::size_t capacity = 0) : queue(capacity) {}

    RingBuffer<int> queue;
    bool busy = false;
    int in_flight = -1;
};

class Simulator {
public:
    Simulator(const Scenario& scenario, const SimulationOptions& options)
        : options_(options),
          topology_(scenario.topology),
          tables_(static_cast<std::size_t>(scenario.topology.node_count())),
          generator_(make_profile(scenario, options), options.seed) {
        for (const RouteConfig& route : scenario.routes) {
            if (route.router < 0 || route.router >= topology_.node_count()) {
                throw std::invalid_argument("route references invalid router");
            }
            if (topology_.node(route.router).kind != NodeKind::Router) {
                throw std::invalid_argument("route source must be a router");
            }
            if (route.next_hop < 0 || route.next_hop >= topology_.node_count()) {
                throw std::invalid_argument("route references invalid next hop");
            }
            tables_[static_cast<std::size_t>(route.router)].add_route(route.prefix, route.next_hop);
        }

        dirs_.reserve(topology_.links().size());
        for (const Link& link : topology_.links()) {
            const auto capacity = static_cast<std::size_t>(link.queue_capacity);
            dirs_.push_back(std::array<LinkDir, 2>{LinkDir{capacity}, LinkDir{capacity}});
        }

        // v0 abstraction: a host sends non-local traffic to its unique adjacent
        // router (its default gateway). Hosts with zero or multiple router
        // neighbours cannot originate traffic.
        gateways_.assign(static_cast<std::size_t>(topology_.node_count()), -1);
        for (const Node& node : topology_.nodes()) {
            if (node.kind != NodeKind::Host) {
                continue;
            }
            int gateway = -1;
            bool ambiguous = false;
            for (const Link& link : topology_.links()) {
                int other = -1;
                if (link.a == node.id) {
                    other = link.b;
                } else if (link.b == node.id) {
                    other = link.a;
                } else {
                    continue;
                }
                if (topology_.node(other).kind == NodeKind::Router) {
                    if (gateway < 0) {
                        gateway = other;
                    } else if (gateway != other) {
                        ambiguous = true;
                    }
                }
            }
            gateways_[static_cast<std::size_t>(node.id)] = ambiguous ? -1 : gateway;
        }

        acls_.resize(static_cast<std::size_t>(topology_.node_count()));
        for (const AclRule& rule : scenario.acls) {
            if (rule.router < 0 || rule.router >= topology_.node_count()) {
                throw std::invalid_argument("acl references invalid router");
            }
            if (topology_.node(rule.router).kind != NodeKind::Router) {
                throw std::invalid_argument("acl source must be a router");
            }
            acls_[static_cast<std::size_t>(rule.router)].push_back(rule);
        }

        // NAT translation table: public IP -> inside host node (hash map).
        nat_tables_.resize(static_cast<std::size_t>(topology_.node_count()));
        for (const NatRule& rule : scenario.nats) {
            if (rule.router < 0 || rule.router >= topology_.node_count()) {
                throw std::invalid_argument("nat references invalid router");
            }
            if (topology_.node(rule.router).kind != NodeKind::Router) {
                throw std::invalid_argument("nat source must be a router");
            }
            if (rule.inside_host < 0 || rule.inside_host >= topology_.node_count() ||
                topology_.node(rule.inside_host).kind != NodeKind::Host) {
                throw std::invalid_argument("nat inside endpoint must be a host");
            }
            auto& table = nat_tables_[static_cast<std::size_t>(rule.router)];
            if (table.find(rule.public_ip) != table.end()) {
                throw std::invalid_argument("duplicate nat mapping on router");
            }
            table.emplace(rule.public_ip, rule.inside_host);
        }

        packets_.reserve(static_cast<std::size_t>(options_.packets));
    }

    SimulationResult run() {
        if (options_.packets > 0) {
            const double first_arrival_ms = generator_.next_interval_seconds() * 1000.0;
            schedule(Event{first_arrival_ms, next_seq(), EventType::Arrival, -1, -1, -1, -1});
        }

        std::uint64_t processed = 0;
        while (!events_.empty()) {
            const Event event = events_.pop();
            if (++processed > options_.max_events) {
                throw std::runtime_error("simulation exceeded max_events");
            }
            last_time_ms_ = event.time_ms;
            switch (event.type) {
            case EventType::Arrival:
                handle_arrival(event);
                break;
            case EventType::TxComplete:
                handle_tx_complete(event);
                break;
            case EventType::Propagate:
                forward(event.packet_id, event.to_node, event.time_ms);
                break;
            }
        }

        return SimulationResult{stats_, last_time_ms_};
    }

private:
    static TrafficProfile make_profile(const Scenario& scenario, const SimulationOptions& options) {
        TrafficProfile profile = scenario.traffic;
        if (options.rate_override_pps > 0.0) {
            if (profile.arrival_model == ArrivalModel::MarkovModulatedPoisson) {
                throw std::invalid_argument("rate override is not supported for MMPP arrivals");
            }
            profile.rate_pps = options.rate_override_pps;
        }
        return profile;
    }

    [[nodiscard]] std::uint64_t next_seq() noexcept { return next_seq_++; }

    void schedule(const Event& event) { events_.push(event); }

    void handle_arrival(const Event& event) {
        if (arrivals_done_ >= options_.packets) {
            return;
        }
        const PacketPlan plan = generator_.next_packet();
        const int packet_id = static_cast<int>(packets_.size());
        packets_.push_back(Packet{plan.src, plan.dst, plan.size_bytes, kInitialTtl, 0, event.time_ms});
        ++stats_.sent;
        ++arrivals_done_;

        if (arrivals_done_ < options_.packets) {
            const double next_arrival_ms = event.time_ms + generator_.next_interval_seconds() * 1000.0;
            schedule(Event{next_arrival_ms, next_seq(), EventType::Arrival, -1, -1, -1, -1});
        }

        forward(packet_id, plan.src, event.time_ms);
    }

    void handle_tx_complete(const Event& event) {
        const Link& link = topology_.link(event.link_id);
        const int dir = (link.a == event.from_node) ? 0 : 1;
        LinkDir& state = dirs_[static_cast<std::size_t>(event.link_id)][static_cast<std::size_t>(dir)];
        state.busy = false;
        state.in_flight = -1;

        // The transmitter is free again; the packet is now propagating and
        // will reach the next node after the link's propagation latency.
        start_next(event.link_id, dir, event.time_ms);
        schedule(Event{event.time_ms + link.latency_ms, next_seq(), EventType::Propagate,
                       event.packet_id, event.link_id, event.from_node, event.to_node});
    }

    void start_next(int link_id, int dir, double now_ms) {
        LinkDir& state = dirs_[static_cast<std::size_t>(link_id)][static_cast<std::size_t>(dir)];
        if (state.busy || state.queue.empty()) {
            return;
        }
        const int packet_id = state.queue.pop().value();
        state.busy = true;
        state.in_flight = packet_id;

        const Link& link = topology_.link(link_id);
        const Packet& packet = packets_[static_cast<std::size_t>(packet_id)];
        // bits / (Mbps * 1e6) seconds * 1000 = bits / (Mbps * 1000) milliseconds
        const double tx_ms = static_cast<double>(packet.size_bytes) * 8.0 / (link.bandwidth_mbps * 1000.0);
        const int from = (dir == 0) ? link.a : link.b;
        const int to = (dir == 0) ? link.b : link.a;
        schedule(Event{now_ms + tx_ms, next_seq(), EventType::TxComplete,
                       packet_id, link_id, from, to});
    }

    [[nodiscard]] bool acl_allows(int node, Ipv4 destination_ip) const {
        // First matching rule wins; default is permit.
        for (const AclRule& rule : acls_[static_cast<std::size_t>(node)]) {
            if (prefix_contains_ip(rule.prefix, destination_ip)) {
                return rule.permit;
            }
        }
        return true;
    }

    void forward(int packet_id, int node, double now_ms) {
        Packet& packet = packets_[static_cast<std::size_t>(packet_id)];
        if (node == packet.dst) {
            stats_.record_delivery(now_ms - packet.created_ms, packet.hops);
            return;
        }

        const Node& current = topology_.node(node);
        int next_hop = -1;
        if (current.kind == NodeKind::Host) {
            next_hop = gateways_[static_cast<std::size_t>(node)];
            if (next_hop < 0) {
                stats_.record_drop(DropReason::NoRoute);
                return;
            }
        } else {
            if (packet.ttl <= 1) {
                stats_.record_drop(DropReason::TtlExpired);
                return;
            }
            --packet.ttl;

            Ipv4 destination_ip = topology_.node(packet.dst).ip;
            if (!acl_allows(node, destination_ip)) {
                stats_.record_drop(DropReason::AclDenied);
                return;
            }
            // Destination NAT: rewrite the public IP to the inside host, then
            // route using the translated destination address.
            const auto& nat_table = nat_tables_[static_cast<std::size_t>(node)];
            const auto nat_found = nat_table.find(destination_ip);
            if (nat_found != nat_table.end()) {
                packet.dst = nat_found->second;
                destination_ip = topology_.node(packet.dst).ip;
                ++stats_.nat_translations;
            }
            const std::optional<int> routed =
                tables_[static_cast<std::size_t>(node)].lookup(destination_ip);
            if (!routed.has_value() || *routed == node) {
                stats_.record_drop(DropReason::NoRoute);
                return;
            }
            next_hop = *routed;
        }

        send_on_link(packet_id, node, next_hop, now_ms);
    }

    void send_on_link(int packet_id, int from, int to, double now_ms) {
        const int link_id = topology_.find_link(from, to);
        if (link_id < 0) {
            stats_.record_drop(DropReason::NoLink);
            return;
        }

        const Link& link = topology_.link(link_id);
        const int dir = (link.a == from) ? 0 : 1;
        LinkDir& state = dirs_[static_cast<std::size_t>(link_id)][static_cast<std::size_t>(dir)];
        if (state.queue.full() || !state.queue.push(packet_id)) {
            stats_.record_drop(DropReason::QueueFull);
            return;
        }
        ++packets_[static_cast<std::size_t>(packet_id)].hops;
        start_next(link_id, dir, now_ms);
    }

    SimulationOptions options_;
    const Topology& topology_;
    std::vector<RoutingTable> tables_;
    TrafficGenerator generator_;
    std::vector<std::array<LinkDir, 2>> dirs_;
    std::vector<std::vector<AclRule>> acls_;
    std::vector<std::unordered_map<Ipv4, int>> nat_tables_;
    std::vector<int> gateways_;
    std::vector<Packet> packets_;
    BinaryHeap<Event, EventLater> events_;
    Stats stats_;
    std::uint64_t next_seq_ = 0;
    std::uint64_t arrivals_done_ = 0;
    double last_time_ms_ = 0.0;
};

} // namespace

SimulationResult run_simulation(const Scenario& scenario, const SimulationOptions& options) {
    Simulator simulator(scenario, options);
    return simulator.run();
}

} // namespace prefix
