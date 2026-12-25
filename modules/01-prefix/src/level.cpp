#include "prefix/level.hpp"

#include <cerrno>
#include <cctype>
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

bool parse_u64_strict(std::string_view text, std::uint64_t& out) {
    if (text.empty()) {
        return false;
    }
    for (const char ch : text) {
        if (ch < '0' || ch > '9') {
            return false;
        }
    }
    const std::string copy(text);
    char* end = nullptr;
    errno = 0;
    const unsigned long long value = std::strtoull(copy.c_str(), &end, 10);
    if (errno == ERANGE || end != copy.c_str() + copy.size()) {
        return false;
    }
    out = static_cast<std::uint64_t>(value);
    return true;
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
    throw LevelError("line " + std::to_string(line_number) + ": " + message);
}

int find_subnet(const Level& level, std::string_view name) {
    for (std::size_t i = 0; i < level.requests.size(); ++i) {
        if (level.requests[i].name == name) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool has_router(const OperationsConfig& operations, std::string_view name) {
    for (const std::string& router : operations.routers) {
        if (router == name) {
            return true;
        }
    }
    return false;
}

} // namespace

Level parse_level(std::string_view text) {
    Level level;
    level.name = "unnamed";
    bool has_base = false;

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
            OperationsConfig& ops = level.operations;

            if (command == "name") {
                const std::string_view rest = trim(line.substr(command.size()));
                if (rest.empty()) {
                    fail(line_number, "name requires a value");
                }
                level.name = std::string(rest);
            } else if (command == "base") {
                if (tokens.size() != 2) {
                    fail(line_number, "usage: base <cidr>");
                }
                const std::optional<IpPrefix> base = parse_prefix(tokens[1]);
                if (!base.has_value()) {
                    fail(line_number, "invalid base prefix: " + std::string(tokens[1]));
                }
                if (base->length > 30) {
                    fail(line_number, "base block must be /30 or larger");
                }
                level.base_block = *base;
                has_base = true;
            } else if (command == "subnet") {
                if (tokens.size() != 3) {
                    fail(line_number, "usage: subnet <name> <required_hosts>");
                }
                std::uint64_t hosts = 0;
                if (!parse_u64_strict(tokens[2], hosts) || hosts == 0) {
                    fail(line_number, "required hosts must be a positive integer");
                }
                const std::string name(tokens[1]);
                for (const SubnetRequest& existing : level.requests) {
                    if (existing.name == name) {
                        fail(line_number, "duplicate subnet name: " + name);
                    }
                }
                level.requests.push_back(SubnetRequest{name, hosts});
            } else if (command == "router") {
                if (tokens.size() != 2) {
                    fail(line_number, "usage: router <name>");
                }
                const std::string name(tokens[1]);
                if (has_router(ops, name)) {
                    fail(line_number, "duplicate router name: " + name);
                }
                ops.routers.push_back(name);
            } else if (command == "routerlink") {
                if (tokens.size() != 6) {
                    fail(line_number, "usage: routerlink <a> <b> <bandwidth_mbps> <latency_ms> <queue_capacity>");
                }
                const std::string a(tokens[1]);
                const std::string b(tokens[2]);
                if (!has_router(ops, a) || !has_router(ops, b)) {
                    fail(line_number, "routerlink references unknown router");
                }
                if (a == b) {
                    fail(line_number, "routerlink must connect two different routers");
                }
                double bandwidth = 0.0;
                double latency = 0.0;
                int queue_capacity = 0;
                if (!parse_double_strict(tokens[3], bandwidth) || !(bandwidth > 0.0)) {
                    fail(line_number, "routerlink bandwidth must be a positive number");
                }
                if (!parse_double_strict(tokens[4], latency) || !(latency >= 0.0)) {
                    fail(line_number, "routerlink latency must be a non-negative number");
                }
                if (!parse_int_strict(tokens[5], queue_capacity) || queue_capacity < 1) {
                    fail(line_number, "routerlink queue capacity must be an integer >= 1");
                }
                for (const RouterLinkConfig& existing : ops.router_links) {
                    if ((existing.a == a && existing.b == b) || (existing.a == b && existing.b == a)) {
                        fail(line_number, "duplicate routerlink between " + a + " and " + b);
                    }
                }
                ops.router_links.push_back(RouterLinkConfig{a, b, bandwidth, latency, queue_capacity});
            } else if (command == "attach") {
                if (tokens.size() != 6) {
                    fail(line_number, "usage: attach <subnet> <router> <bandwidth_mbps> <latency_ms> <queue_capacity>");
                }
                if (find_subnet(level, tokens[1]) < 0) {
                    fail(line_number, "attach references unknown subnet: " + std::string(tokens[1]));
                }
                if (!has_router(ops, tokens[2])) {
                    fail(line_number, "attach references unknown router: " + std::string(tokens[2]));
                }
                for (const AttachmentConfig& existing : ops.attachments) {
                    if (existing.subnet == tokens[1]) {
                        fail(line_number, "duplicate attach for subnet: " + std::string(tokens[1]));
                    }
                }
                double bandwidth = 0.0;
                double latency = 0.0;
                int queue_capacity = 0;
                if (!parse_double_strict(tokens[3], bandwidth) || !(bandwidth > 0.0)) {
                    fail(line_number, "attach bandwidth must be a positive number");
                }
                if (!parse_double_strict(tokens[4], latency) || !(latency >= 0.0)) {
                    fail(line_number, "attach latency must be a non-negative number");
                }
                if (!parse_int_strict(tokens[5], queue_capacity) || queue_capacity < 1) {
                    fail(line_number, "attach queue capacity must be an integer >= 1");
                }
                ops.attachments.push_back(AttachmentConfig{std::string(tokens[1]), std::string(tokens[2]),
                                                           bandwidth, latency, queue_capacity});
            } else if (command == "flow") {
                if (tokens.size() != 4) {
                    fail(line_number, "usage: flow <src_subnet> <dst_subnet> <weight>");
                }
                if (find_subnet(level, tokens[1]) < 0 || find_subnet(level, tokens[2]) < 0) {
                    fail(line_number, "flow references unknown subnet");
                }
                if (tokens[1] == tokens[2]) {
                    fail(line_number, "flow source and destination subnet must differ");
                }
                double weight = 0.0;
                if (!parse_double_strict(tokens[3], weight) || !(weight > 0.0)) {
                    fail(line_number, "flow weight must be a positive number");
                }
                ops.flows.push_back(FlowConfig{std::string(tokens[1]), std::string(tokens[2]), weight});
            } else if (command == "routing") {
                if (tokens.size() != 2) {
                    fail(line_number, "usage: routing <ospf|rip>");
                }
                if (tokens[1] == "ospf") {
                    ops.routing_protocol = RoutingProtocol::Ospf;
                } else if (tokens[1] == "rip") {
                    ops.routing_protocol = RoutingProtocol::Rip;
                } else {
                    fail(line_number, "unknown routing protocol: " + std::string(tokens[1]));
                }
            } else if (command == "rate") {
                if (tokens.size() != 2) {
                    fail(line_number, "usage: rate <packets_per_second>");
                }
                double rate = 0.0;
                if (!parse_double_strict(tokens[1], rate) || !(rate > 0.0)) {
                    fail(line_number, "rate must be a positive number");
                }
                ops.rate_pps = rate;
            } else if (command == "arrivals") {
                if (tokens.size() < 2) {
                    fail(line_number, "usage: arrivals poisson | arrivals mmpp ...");
                }
                if (tokens[1] == "poisson") {
                    if (tokens.size() != 2) {
                        fail(line_number, "usage: arrivals poisson");
                    }
                    ops.arrival_model = ArrivalModel::Poisson;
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
                    ops.arrival_model = ArrivalModel::MarkovModulatedPoisson;
                    ops.mmpp = MmppConfig{low_rate, high_rate, q_low_to_high, q_high_to_low, start_high};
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
                ops.min_size_bytes = min_size;
                ops.max_size_bytes = max_size;
            } else if (command == "target_p95") {
                if (tokens.size() != 2) {
                    fail(line_number, "usage: target_p95 <milliseconds>");
                }
                double target = 0.0;
                if (!parse_double_strict(tokens[1], target) || !(target > 0.0)) {
                    fail(line_number, "target_p95 must be a positive number");
                }
                ops.target_p95_ms = target;
            } else if (command == "packets") {
                if (tokens.size() != 2) {
                    fail(line_number, "usage: packets <count>");
                }
                std::uint64_t count = 0;
                if (!parse_u64_strict(tokens[1], count) || count == 0) {
                    fail(line_number, "packets must be a positive integer");
                }
                ops.default_packets = count;
            } else if (command == "seed") {
                if (tokens.size() != 2) {
                    fail(line_number, "usage: seed <value>");
                }
                std::uint64_t seed = 0;
                if (!parse_u64_strict(tokens[1], seed)) {
                    fail(line_number, "seed must be a non-negative integer");
                }
                ops.default_seed = seed;
            } else {
                fail(line_number, "unknown command: " + std::string(command));
            }
        }

        if (newline == std::string_view::npos) {
            break;
        }
        position = newline + 1;
    }

    if (!has_base) {
        throw LevelError("level has no base block (use: base <cidr>)");
    }
    if (level.requests.empty()) {
        throw LevelError("level has no subnet requests (use: subnet <name> <required_hosts>)");
    }

    OperationsConfig& ops = level.operations;
    const bool has_operations = !ops.routers.empty() || !ops.router_links.empty() ||
                                !ops.attachments.empty() || !ops.flows.empty();
    if (has_operations) {
        if (ops.routers.empty()) {
            throw LevelError("operations config requires at least one router");
        }
        for (const std::string& router : ops.routers) {
            for (const SubnetRequest& request : level.requests) {
                if (router == request.name) {
                    throw LevelError("router name conflicts with subnet name: " + router);
                }
            }
        }
        for (const SubnetRequest& request : level.requests) {
            bool attached = false;
            for (const AttachmentConfig& attachment : ops.attachments) {
                if (attachment.subnet == request.name) {
                    attached = true;
                    break;
                }
            }
            if (!attached) {
                throw LevelError("operations config is missing attach for subnet: " + request.name);
            }
        }
        if (ops.flows.empty()) {
            throw LevelError("operations config requires at least one flow");
        }
        ops.enabled = true;
    }
    return level;
}

Level load_level_file(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw LevelError("cannot open level file: " + path);
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return parse_level(buffer.str());
}

const std::string& default_level_text() {
    static const std::string text = R"(
# vlsm-101: plan a small branch network inside one /22
name vlsm-101

base 192.168.0.0/22

subnet hq 200
subnet branch-a 100
subnet branch-b 100
subnet dmz 25
subnet guest 10
subnet wan-link 2
)";
    return text;
}

} // namespace prefix
