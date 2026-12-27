#include "prefix/scenario.hpp"

#include <cctype>
#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace prefix {
namespace {

std::string_view trim(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0) {
        text.remove_suffix(1);
    }
    return text;
}

std::vector<std::string_view> split_tokens(std::string_view line) {
    std::vector<std::string_view> tokens;
    std::size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i])) != 0) {
            ++i;
        }
        if (i >= line.size()) {
            break;
        }
        std::size_t j = i;
        while (j < line.size() && std::isspace(static_cast<unsigned char>(line[j])) == 0) {
            ++j;
        }
        tokens.push_back(line.substr(i, j - i));
        i = j;
    }
    return tokens;
}

bool parse_double_strict(std::string_view text, double& out) {
    if (text.empty()) {
        return false;
    }
    const std::string copy(text);
    char* end = nullptr;
    errno = 0;
    const double value = std::strtod(copy.c_str(), &end);
    if (errno != 0 || end != copy.c_str() + copy.size() || !std::isfinite(value)) {
        return false;
    }
    out = value;
    return true;
}

bool parse_int_strict(std::string_view text, int& out) {
    if (text.empty()) {
        return false;
    }
    const std::string copy(text);
    char* end = nullptr;
    errno = 0;
    const long value = std::strtol(copy.c_str(), &end, 10);
    if (errno != 0 || end != copy.c_str() + copy.size() || value < INT_MIN || value > INT_MAX) {
        return false;
    }
    out = static_cast<int>(value);
    return true;
}

[[noreturn]] void fail(int line_number, const std::string& message) {
    throw ScenarioError("line " + std::to_string(line_number) + ": " + message);
}

} // namespace

Scenario parse_scenario(std::string_view text) {
    Scenario scenario;
    scenario.name = "unnamed";

    std::size_t position = 0;
    int line_number = 0;
    while (position <= text.size()) {
        const std::size_t newline = text.find('\n', position);
        std::string_view line = (newline == std::string_view::npos)
                                    ? text.substr(position)
                                    : text.substr(position, newline - position);
        ++line_number;

        const std::size_t hash = line.find('#');
        if (hash != std::string_view::npos) {
            line = line.substr(0, hash);
        }
        line = trim(line);

        if (!line.empty()) {
            const std::vector<std::string_view> tokens = split_tokens(line);
            const std::string_view command = tokens[0];

            if (command == "name") {
                const std::string_view rest = trim(line.substr(command.size()));
                if (rest.empty()) {
                    fail(line_number, "name requires a value");
                }
                scenario.name = std::string(rest);
            } else if (command == "host") {
                if (tokens.size() != 3) {
                    fail(line_number, "usage: host <name> <ipv4>");
                }
                const std::optional<Ipv4> ip = parse_ipv4(tokens[2]);
                if (!ip.has_value()) {
                    fail(line_number, "invalid IPv4 address: " + std::string(tokens[2]));
                }
                try {
                    scenario.topology.add_host(std::string(tokens[1]), *ip);
                } catch (const std::exception& e) {
                    fail(line_number, e.what());
                }
            } else if (command == "router") {
                if (tokens.size() != 2) {
                    fail(line_number, "usage: router <name>");
                }
                try {
                    scenario.topology.add_router(std::string(tokens[1]));
                } catch (const std::exception& e) {
                    fail(line_number, e.what());
                }
            } else if (command == "link") {
                if (tokens.size() != 6) {
                    fail(line_number, "usage: link <a> <b> <bandwidth_mbps> <latency_ms> <queue_capacity>");
                }
                const int a = scenario.topology.find_node(tokens[1]);
                const int b = scenario.topology.find_node(tokens[2]);
                if (a < 0 || b < 0) {
                    fail(line_number, "link references unknown node");
                }
                double bandwidth = 0.0;
                double latency = 0.0;
                int queue_capacity = 0;
                if (!parse_double_strict(tokens[3], bandwidth) || !(bandwidth > 0.0)) {
                    fail(line_number, "link bandwidth must be a positive number");
                }
                if (!parse_double_strict(tokens[4], latency) || !(latency >= 0.0)) {
                    fail(line_number, "link latency must be a non-negative number");
                }
                if (!parse_int_strict(tokens[5], queue_capacity) || queue_capacity < 1) {
                    fail(line_number, "link queue capacity must be an integer >= 1");
                }
                try {
                    scenario.topology.add_link(a, b, bandwidth, latency, queue_capacity);
                } catch (const std::exception& e) {
                    fail(line_number, e.what());
                }
            } else if (command == "route") {
                if (tokens.size() != 4) {
                    fail(line_number, "usage: route <router> <prefix> <next_hop>");
                }
                const int router = scenario.topology.find_node(tokens[1]);
                if (router < 0) {
                    fail(line_number, "route references unknown router: " + std::string(tokens[1]));
                }
                if (scenario.topology.node(router).kind != NodeKind::Router) {
                    fail(line_number, "route source must be a router: " + std::string(tokens[1]));
                }
                const std::optional<IpPrefix> prefix = parse_prefix(tokens[2]);
                if (!prefix.has_value()) {
                    fail(line_number, "invalid route prefix: " + std::string(tokens[2]));
                }
                const int next_hop = scenario.topology.find_node(tokens[3]);
                if (next_hop < 0) {
                    fail(line_number, "route references unknown next hop: " + std::string(tokens[3]));
                }
                scenario.routes.push_back(RouteConfig{router, *prefix, next_hop});
            } else if (command == "acl") {
                if (tokens.size() != 4) {
                    fail(line_number, "usage: acl <router> <permit|deny> <destination_prefix>");
                }
                const int router = scenario.topology.find_node(tokens[1]);
                if (router < 0) {
                    fail(line_number, "acl references unknown router: " + std::string(tokens[1]));
                }
                if (scenario.topology.node(router).kind != NodeKind::Router) {
                    fail(line_number, "acl source must be a router: " + std::string(tokens[1]));
                }
                bool permit = true;
                if (tokens[2] == "permit") {
                    permit = true;
                } else if (tokens[2] == "deny") {
                    permit = false;
                } else {
                    fail(line_number, "acl action must be 'permit' or 'deny'");
                }
                const std::optional<IpPrefix> prefix = parse_prefix(tokens[3]);
                if (!prefix.has_value()) {
                    fail(line_number, "invalid acl prefix: " + std::string(tokens[3]));
                }
                scenario.acls.push_back(AclRule{router, permit, *prefix});
            } else if (command == "nat") {
                if (tokens.size() != 4) {
                    fail(line_number, "usage: nat <router> <public_ip> <inside_host>");
                }
                const int router = scenario.topology.find_node(tokens[1]);
                if (router < 0) {
                    fail(line_number, "nat references unknown router: " + std::string(tokens[1]));
                }
                if (scenario.topology.node(router).kind != NodeKind::Router) {
                    fail(line_number, "nat source must be a router: " + std::string(tokens[1]));
                }
                const std::optional<Ipv4> public_ip = parse_ipv4(tokens[2]);
                if (!public_ip.has_value()) {
                    fail(line_number, "invalid nat public IP: " + std::string(tokens[2]));
                }
                const int inside_host = scenario.topology.find_node(tokens[3]);
                if (inside_host < 0) {
                    fail(line_number, "nat references unknown inside host: " + std::string(tokens[3]));
                }
                if (scenario.topology.node(inside_host).kind != NodeKind::Host) {
                    fail(line_number, "nat inside endpoint must be a host: " + std::string(tokens[3]));
                }
                for (const NatRule& existing : scenario.nats) {
                    if (existing.router == router && existing.public_ip == *public_ip) {
                        fail(line_number, "duplicate nat mapping for " + std::string(tokens[2]) +
                                              " on router " + std::string(tokens[1]));
                    }
                }
                scenario.nats.push_back(NatRule{router, *public_ip, inside_host});
            } else if (command == "rate") {
                if (tokens.size() != 2) {
                    fail(line_number, "usage: rate <packets_per_second>");
                }
                double rate = 0.0;
                if (!parse_double_strict(tokens[1], rate) || !(rate > 0.0)) {
                    fail(line_number, "rate must be a positive number");
                }
                scenario.traffic.rate_pps = rate;
            } else if (command == "source" || command == "dest") {
                if (tokens.size() != 3) {
                    fail(line_number, "usage: " + std::string(command) + " <host> <weight>");
                }
                const int node = scenario.topology.find_node(tokens[1]);
                if (node < 0) {
                    fail(line_number, "traffic references unknown host: " + std::string(tokens[1]));
                }
                if (scenario.topology.node(node).kind != NodeKind::Host) {
                    fail(line_number, "traffic endpoint must be a host: " + std::string(tokens[1]));
                }
                double weight = 0.0;
                if (!parse_double_strict(tokens[2], weight) || weight < 0.0) {
                    fail(line_number, "traffic weight must be a non-negative number");
                }
                const WeightedNode entry{node, weight};
                if (command == "source") {
                    scenario.traffic.sources.push_back(entry);
                } else {
                    scenario.traffic.destinations.push_back(entry);
                }
            } else if (command == "flow") {
                if (tokens.size() != 4) {
                    fail(line_number, "usage: flow <src_host> <dst_host> <weight>");
                }
                const int src = scenario.topology.find_node(tokens[1]);
                const int dst = scenario.topology.find_node(tokens[2]);
                if (src < 0 || dst < 0) {
                    fail(line_number, "flow references unknown host");
                }
                if (scenario.topology.node(src).kind != NodeKind::Host ||
                    scenario.topology.node(dst).kind != NodeKind::Host) {
                    fail(line_number, "flow endpoint must be a host");
                }
                double weight = 0.0;
                if (!parse_double_strict(tokens[3], weight) || weight < 0.0) {
                    fail(line_number, "flow weight must be a non-negative number");
                }
                scenario.traffic.flows.push_back(TrafficFlow{src, dst, weight});
            } else if (command == "dest_model") {
                if (tokens.size() < 2 || tokens.size() > 3) {
                    fail(line_number, "usage: dest_model weighted|uniform|zipf [exponent]");
                }
                if (tokens[1] == "weighted") {
                    if (tokens.size() != 2) {
                        fail(line_number, "dest_model weighted takes no exponent");
                    }
                    scenario.traffic.destination_model = DestinationModel::Weighted;
                } else if (tokens[1] == "uniform") {
                    if (tokens.size() != 2) {
                        fail(line_number, "dest_model uniform takes no exponent");
                    }
                    scenario.traffic.destination_model = DestinationModel::Uniform;
                } else if (tokens[1] == "zipf") {
                    if (tokens.size() != 3) {
                        fail(line_number, "dest_model zipf requires an exponent");
                    }
                    double exponent = 0.0;
                    if (!parse_double_strict(tokens[2], exponent) || exponent < 0.0) {
                        fail(line_number, "Zipf exponent must be a non-negative number");
                    }
                    scenario.traffic.destination_model = DestinationModel::Zipf;
                    scenario.traffic.zipf_exponent = exponent;
                } else {
                    fail(line_number, "unknown destination model: " + std::string(tokens[1]));
                }
            } else if (command == "arrivals") {
                if (tokens.size() < 2) {
                    fail(line_number, "usage: arrivals poisson | arrivals mmpp ...");
                }
                if (tokens[1] == "poisson") {
                    if (tokens.size() != 2) {
                        fail(line_number, "usage: arrivals poisson");
                    }
                    scenario.traffic.arrival_model = ArrivalModel::Poisson;
                } else if (tokens[1] == "mmpp") {
                    if (tokens.size() != 7) {
                        fail(line_number,
                             "usage: arrivals mmpp <low_pps> <high_pps> <q_low_to_high> <q_high_to_low> <low|high>");
                    }
                    double low_rate = 0.0;
                    double high_rate = 0.0;
                    double q_low_to_high = 0.0;
                    double q_high_to_low = 0.0;
                    if (!parse_double_strict(tokens[2], low_rate) || !(low_rate > 0.0) ||
                        !parse_double_strict(tokens[3], high_rate) || !(high_rate > 0.0)) {
                        fail(line_number, "MMPP rates must be positive numbers");
                    }
                    if (!parse_double_strict(tokens[4], q_low_to_high) || q_low_to_high < 0.0) {
                        fail(line_number, "MMPP q_low_to_high must be a non-negative number");
                    }
                    if (!parse_double_strict(tokens[5], q_high_to_low) || q_high_to_low < 0.0) {
                        fail(line_number, "MMPP q_high_to_low must be a non-negative number");
                    }
                    bool start_high = false;
                    if (tokens[6] == "low") {
                        start_high = false;
                    } else if (tokens[6] == "high") {
                        start_high = true;
                    } else {
                        fail(line_number, "MMPP initial state must be 'low' or 'high'");
                    }
                    scenario.traffic.arrival_model = ArrivalModel::MarkovModulatedPoisson;
                    scenario.traffic.mmpp =
                        MmppConfig{low_rate, high_rate, q_low_to_high, q_high_to_low, start_high};
                } else {
                    fail(line_number, "unknown arrival model: " + std::string(tokens[1]));
                }
            } else if (command == "size") {
                if (tokens.size() != 3) {
                    fail(line_number, "usage: size <min_bytes> <max_bytes>");
                }
                int min_size = 0;
                int max_size = 0;
                if (!parse_int_strict(tokens[1], min_size) || !parse_int_strict(tokens[2], max_size) ||
                    min_size < 1 || max_size < min_size) {
                    fail(line_number, "packet size range must satisfy 1 <= min <= max");
                }
                scenario.traffic.min_size_bytes = min_size;
                scenario.traffic.max_size_bytes = max_size;
            } else {
                fail(line_number, "unknown command: " + std::string(command));
            }
        }

        if (newline == std::string_view::npos) {
            break;
        }
        position = newline + 1;
    }

    if (!scenario.traffic.flows.empty()) {
        double flow_sum = 0.0;
        for (const TrafficFlow& flow : scenario.traffic.flows) {
            flow_sum += flow.weight;
        }
        if (!(flow_sum > 0.0)) {
            throw ScenarioError("flow weights must sum to a positive value");
        }
        return scenario;
    }

    if (scenario.traffic.sources.empty()) {
        throw ScenarioError("scenario has no traffic sources (use: source <host> <weight>)");
    }
    if (scenario.traffic.destinations.empty()) {
        throw ScenarioError("scenario has no traffic destinations (use: dest <host> <weight>)");
    }
    const auto weight_sum = [](const std::vector<WeightedNode>& nodes) {
        double sum = 0.0;
        for (const WeightedNode& entry : nodes) {
            sum += entry.weight;
        }
        return sum;
    };
    if (!(weight_sum(scenario.traffic.sources) > 0.0)) {
        throw ScenarioError("traffic source weights must sum to a positive value");
    }
    if (!(weight_sum(scenario.traffic.destinations) > 0.0)) {
        throw ScenarioError("traffic destination weights must sum to a positive value");
    }
    return scenario;
}

Scenario load_scenario_file(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw ScenarioError("cannot open scenario file: " + path);
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return parse_scenario(buffer.str());
}

const std::string& default_scenario_text() {
    static const std::string text = R"(
# demo-office: two branch hosts talk to a server across a 10 Mbps bottleneck
name demo-office

host h1 10.0.1.10
host h2 10.0.1.20
host h3 10.0.2.30
router r1
router r2

link h1 r1 100 1 32
link h2 r1 100 1 32
link r1 r2 10 5 16
link r2 h3 100 1 32

route r1 10.0.1.10/32 h1
route r1 10.0.1.20/32 h2
route r1 10.0.2.0/24 r2
route r2 10.0.2.30/32 h3
route r2 10.0.1.0/24 r1

rate 1400
source h1 3
source h2 1
dest h3 1
size 64 1500
)";
    return text;
}

} // namespace prefix
