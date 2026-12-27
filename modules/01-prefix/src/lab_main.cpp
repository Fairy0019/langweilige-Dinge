#include "prefix/auth.hpp"
#include "prefix/domain_tree.hpp"
#include "prefix/ipv6_trie.hpp"
#include "prefix/lru_cache.hpp"
#include "prefix/stats.hpp"
#include "prefix/traffic.hpp"
#include "prefix/vlan_stp.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void print_usage(const char* program) {
    std::cout << "Usage: " << program << " <command> [args]\n"
              << "\n"
              << "Commands:\n"
              << "  mmpp <low_pps> <high_pps> <q_low_to_high> <q_high_to_low> <samples> <seed>\n"
              << "      compare the analytic MMPP average rate with simulation\n"
              << "  chi-square <bins> <samples> <seed>\n"
              << "      chi-square uniformity test on mt19937_64 draws\n"
              << "  zipf <exponent> <ranks> <samples> <seed>\n"
              << "      compare theoretical Zipf weights with sampled frequencies\n"
              << "  dns\n"
              << "      resolve names in a small DNS-style domain tree (exact + wildcard)\n"
              << "  cdn <capacity> <objects> <requests> <zipf_exponent> <seed>\n"
              << "      simulate an LRU cache over a Zipf request stream\n"
              << "  ipv6\n"
              << "      longest-prefix match demo on a 128-bit IPv6 prefix trie\n"
              << "  stp\n"
              << "      STP spanning tree (Kruskal + union-find) and VLAN reachability demo\n"
              << "  users add <file> <name> <password> [iterations]\n"
              << "      add a user (PBKDF2-HMAC-SHA256) to a users file for prefix_server --users\n"
              << "  users list <file>\n"
              << "      list users in a users file\n"
              << "  help\n";
}

bool parse_u64(const std::string& text, std::uint64_t& out) {
    try {
        std::size_t pos = 0;
        const unsigned long long value = std::stoull(text, &pos, 10);
        if (pos != text.size()) {
            return false;
        }
        out = static_cast<std::uint64_t>(value);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool parse_double(const std::string& text, double& out) {
    try {
        std::size_t pos = 0;
        const double value = std::stod(text, &pos);
        if (pos != text.size() || !std::isfinite(value)) {
            return false;
        }
        out = value;
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

int run_mmpp(int argc, char** argv) {
    if (argc != 8) {
        std::cerr << "error: usage: mmpp <low_pps> <high_pps> <q_low_to_high> <q_high_to_low> <samples> <seed>\n";
        return 2;
    }
    double low = 0.0;
    double high = 0.0;
    double q_low_to_high = 0.0;
    double q_high_to_low = 0.0;
    std::uint64_t samples = 0;
    std::uint64_t seed = 0;
    if (!parse_double(argv[2], low) || !(low > 0.0) || !parse_double(argv[3], high) || !(high > 0.0) ||
        !parse_double(argv[4], q_low_to_high) || q_low_to_high < 0.0 ||
        !parse_double(argv[5], q_high_to_low) || q_high_to_low < 0.0 ||
        !parse_u64(argv[6], samples) || samples == 0 || !parse_u64(argv[7], seed)) {
        std::cerr << "error: invalid mmpp arguments\n";
        return 2;
    }
    if (!(q_low_to_high + q_high_to_low > 0.0)) {
        std::cerr << "error: q_low_to_high + q_high_to_low must be positive\n";
        return 2;
    }

    prefix::TrafficProfile profile;
    profile.rate_pps = 1.0;
    profile.sources = {{0, 1.0}};
    profile.destinations = {{1, 1.0}};
    profile.arrival_model = prefix::ArrivalModel::MarkovModulatedPoisson;
    profile.mmpp = prefix::MmppConfig{low, high, q_low_to_high, q_high_to_low, false};

    prefix::TrafficGenerator generator(profile, seed);
    double total_seconds = 0.0;
    for (std::uint64_t i = 0; i < samples; ++i) {
        total_seconds += generator.next_interval_seconds();
    }
    const double simulated_rate = static_cast<double>(samples) / total_seconds;
    const double pi_high = q_low_to_high / (q_low_to_high + q_high_to_low);
    const double analytic_rate = (1.0 - pi_high) * low + pi_high * high;
    const double relative_error = std::fabs(simulated_rate - analytic_rate) / analytic_rate * 100.0;

    std::cout << std::fixed << std::setprecision(2);
    std::cout << "MMPP: low=" << low << " pps, high=" << high << " pps, q_low_to_high="
              << q_low_to_high << "/s, q_high_to_low=" << q_high_to_low << "/s\n";
    std::cout << std::setprecision(4) << "pi_high (analytic)  : " << pi_high << "\n";
    std::cout << std::setprecision(2) << "avg rate (analytic) : " << analytic_rate << " pps\n";
    std::cout << "avg rate (simulated): " << simulated_rate << " pps\n";
    std::cout << "relative error      : " << relative_error << "%\n";
    return 0;
}

int run_chi_square(int argc, char** argv) {
    if (argc != 5) {
        std::cerr << "error: usage: chi-square <bins> <samples> <seed>\n";
        return 2;
    }
    std::uint64_t bins = 0;
    std::uint64_t samples = 0;
    std::uint64_t seed = 0;
    if (!parse_u64(argv[2], bins) || bins < 2 || bins > 1000000 || !parse_u64(argv[3], samples) ||
        samples == 0 || !parse_u64(argv[4], seed)) {
        std::cerr << "error: invalid chi-square arguments\n";
        return 2;
    }

    std::mt19937_64 rng(seed);
    std::uniform_int_distribution<std::uint64_t> distribution(0, bins - 1);
    std::vector<std::uint64_t> counts(static_cast<std::size_t>(bins), 0);
    for (std::uint64_t i = 0; i < samples; ++i) {
        ++counts[static_cast<std::size_t>(distribution(rng))];
    }
    const prefix::ChiSquareResult result = prefix::chi_square_uniform(counts);

    std::cout << std::fixed << std::setprecision(4);
    std::cout << "Chi-square uniformity test: bins=" << bins << ", samples=" << samples
              << ", seed=" << seed << "\n";
    std::cout << "statistic = " << result.statistic << ", df = " << result.degrees_of_freedom
              << ", p-value = " << result.p_value << "\n";
    std::cout << "verdict   = "
              << (result.uniform_at_5pct ? "consistent with uniform (fail to reject at alpha=0.05)"
                                         : "not uniform at alpha=0.05")
              << "\n";
    return 0;
}

int run_zipf(int argc, char** argv) {
    if (argc != 6) {
        std::cerr << "error: usage: zipf <exponent> <ranks> <samples> <seed>\n";
        return 2;
    }
    double exponent = 0.0;
    std::uint64_t ranks = 0;
    std::uint64_t samples = 0;
    std::uint64_t seed = 0;
    if (!parse_double(argv[2], exponent) || exponent < 0.0 || !parse_u64(argv[3], ranks) ||
        ranks == 0 || ranks > 10000 || !parse_u64(argv[4], samples) || samples == 0 ||
        !parse_u64(argv[5], seed)) {
        std::cerr << "error: invalid zipf arguments\n";
        return 2;
    }

    prefix::TrafficProfile profile;
    profile.rate_pps = 1.0;
    profile.sources = {{0, 1.0}};
    for (std::uint64_t rank = 0; rank < ranks; ++rank) {
        profile.destinations.push_back(prefix::WeightedNode{static_cast<int>(rank + 1), 1.0});
    }
    profile.destination_model = prefix::DestinationModel::Zipf;
    profile.zipf_exponent = exponent;
    profile.min_size_bytes = 64;
    profile.max_size_bytes = 64;

    prefix::TrafficGenerator generator(profile, seed);
    std::vector<std::uint64_t> counts(static_cast<std::size_t>(ranks), 0);
    for (std::uint64_t i = 0; i < samples; ++i) {
        const prefix::PacketPlan plan = generator.next_packet();
        const std::size_t index = static_cast<std::size_t>(plan.dst - 1);
        if (index < counts.size()) {
            ++counts[index];
        }
    }

    double weight_sum = 0.0;
    for (std::uint64_t rank = 0; rank < ranks; ++rank) {
        weight_sum += 1.0 / std::pow(static_cast<double>(rank + 1), exponent);
    }

    std::cout << std::fixed << std::setprecision(4);
    std::cout << "Zipf destinations: exponent=" << exponent << ", ranks=" << ranks
              << ", samples=" << samples << ", seed=" << seed << "\n";
    std::cout << "rank  theoretical  empirical  count\n";
    for (std::uint64_t rank = 0; rank < ranks; ++rank) {
        const double theoretical =
            (1.0 / std::pow(static_cast<double>(rank + 1), exponent)) / weight_sum;
        const double empirical = static_cast<double>(counts[static_cast<std::size_t>(rank)]) /
                                 static_cast<double>(samples);
        std::cout << std::setw(4) << (rank + 1) << "  " << std::setw(11) << theoretical << "  "
                  << std::setw(9) << empirical << "  " << counts[static_cast<std::size_t>(rank)]
                  << "\n";
    }
    return 0;
}

int run_dns() {
    prefix::DomainTree<std::string> tree;
    tree.insert("example.com", "zone: example.com");
    tree.insert("www.example.com", "10.0.1.10 (A)");
    tree.insert("api.example.com", "10.0.2.20 (A)");
    tree.insert("mail.example.com", "10.0.3.30 (A)");
    tree.insert("*.example.com", "10.0.9.9 (wildcard)");
    tree.insert("example.net", "zone: example.net");
    tree.insert("*.cdn.example.net", "10.0.8.8 (wildcard CDN)");

    const char* queries[] = {
        "www.example.com",       "WWW.Example.COM.",     "api.example.com",
        "blog.example.com",      "deep.blog.example.com", "shop.cdn.example.net",
        "unknown.org",           "example.com",            "example.net",
    };

    std::cout << "DNS domain tree demo (" << tree.size() << " records)\n";
    for (const char* query : queries) {
        const std::optional<std::string> exact = tree.exact_lookup(query);
        if (exact.has_value()) {
            std::cout << std::left << std::setw(26) << query << " exact    -> " << *exact << "\n";
            continue;
        }
        const std::optional<std::string> resolved = tree.resolve(query);
        if (resolved.has_value()) {
            std::cout << std::left << std::setw(26) << query << " wildcard -> " << *resolved << "\n";
        } else {
            std::cout << std::left << std::setw(26) << query << " NXDOMAIN\n";
        }
    }
    return 0;
}

int run_cdn(int argc, char** argv) {
    if (argc != 7) {
        std::cerr << "error: usage: cdn <capacity> <objects> <requests> <zipf_exponent> <seed>\n";
        return 2;
    }
    std::uint64_t capacity = 0;
    std::uint64_t objects = 0;
    std::uint64_t requests = 0;
    double exponent = 0.0;
    std::uint64_t seed = 0;
    if (!parse_u64(argv[2], capacity) || !parse_u64(argv[3], objects) || objects == 0 ||
        objects > 1000000 || !parse_u64(argv[4], requests) || requests == 0 ||
        !parse_double(argv[5], exponent) || exponent < 0.0 || !parse_u64(argv[6], seed)) {
        std::cerr << "error: invalid cdn arguments\n";
        return 2;
    }

    const auto object_count = static_cast<std::size_t>(objects);
    std::vector<double> weights(object_count, 0.0);
    double weight_sum = 0.0;
    for (std::size_t i = 0; i < object_count; ++i) {
        weights[i] = 1.0 / std::pow(static_cast<double>(i + 1), exponent);
        weight_sum += weights[i];
    }
    std::discrete_distribution<std::size_t> popularity(weights.begin(), weights.end());
    std::mt19937_64 rng(seed);

    prefix::LruCache<std::size_t, std::size_t> cache(static_cast<std::size_t>(capacity));
    for (std::uint64_t i = 0; i < requests; ++i) {
        const std::size_t object = popularity(rng);
        if (!cache.get(object).has_value()) {
            cache.put(object, object);
        }
    }

    const std::size_t cached_slots =
        std::min(static_cast<std::size_t>(capacity), object_count);
    double oracle_weight = 0.0;
    for (std::size_t i = 0; i < cached_slots; ++i) {
        oracle_weight += weights[i];
    }
    const double oracle_hit_rate = oracle_weight / weight_sum * 100.0;

    std::cout << std::fixed;
    std::cout << "CDN cache simulation (LRU, hash map + doubly linked list)\n";
    std::cout << "objects=" << objects << ", requests=" << requests
              << ", zipf_exponent=" << std::setprecision(2) << exponent
              << ", capacity=" << capacity << ", seed=" << seed << "\n";
    std::cout << std::setprecision(2);
    std::cout << "LRU hits=" << cache.hits() << ", misses=" << cache.misses()
              << ", evictions=" << cache.evictions() << "\n";
    std::cout << "LRU hit rate                 : " << (cache.hit_rate() * 100.0) << "%\n";
    std::cout << "top-capacity static oracle   : " << oracle_hit_rate << "%\n";
    std::cout << "no-cache baseline            : 0.00%\n";
    return 0;
}

int run_ipv6() {
    prefix::Ipv6Trie<std::string> trie;
    const auto add = [&trie](const char* prefix, const char* label) {
        const std::optional<prefix::Ipv6Prefix> parsed = prefix::parse_ipv6_prefix(prefix);
        if (!parsed.has_value()) {
            throw std::runtime_error(std::string("invalid IPv6 prefix: ") + prefix);
        }
        trie.insert(*parsed, label);
    };
    add("::/0", "default route");
    add("2001:db8::/32", "ISP block");
    add("2001:db8:1::/48", "branch A");
    add("2001:db8:1:2::/64", "LAN A2");

    const char* addresses[] = {
        "2001:db8:1:2::42",
        "2001:0db8:0001:0003:0000:0000:0000:0001",
        "2001:db8:2::1",
        "2001:db9::1",
        "fe80::1",
    };
    std::cout << "IPv6 prefix trie demo (" << trie.size() << " prefixes)\n";
    for (const char* address : addresses) {
        const std::optional<prefix::Ipv6> parsed = prefix::parse_ipv6(address);
        if (!parsed.has_value()) {
            std::cout << address << " : INVALID\n";
            continue;
        }
        const std::optional<std::string> match = trie.longest_match(*parsed);
        std::cout << std::left << std::setw(42) << prefix::format_ipv6(*parsed) << " -> "
                  << (match.has_value() ? *match : "<no match>") << "\n";
    }
    return 0;
}

int run_stp() {
    // Switches A(0), B(1), C(2), D(3).
    const char* names[] = {"A", "B", "C", "D"};
    std::vector<prefix::SwitchLink> links = {
        prefix::SwitchLink{0, 1, 1000.0, 0, 0},  // A-B trunk
        prefix::SwitchLink{1, 2, 1000.0, 10, 0}, // B-C access VLAN 10
        prefix::SwitchLink{2, 3, 100.0, 0, 0},   // C-D trunk
        prefix::SwitchLink{0, 3, 100.0, 10, 0},  // A-D access VLAN 10 (redundant)
        prefix::SwitchLink{1, 3, 100.0, 0, 0},   // B-D trunk (redundant)
    };
    const prefix::StpResult stp = prefix::compute_spanning_tree(links, 4);

    std::cout << std::fixed << "STP demo (Kruskal spanning tree + union-find)\n";
    for (std::size_t i = 0; i < links.size(); ++i) {
        const prefix::SwitchLink& link = links[i];
        const bool forwarding =
            std::find(stp.forwarding.begin(), stp.forwarding.end(), static_cast<int>(i)) != stp.forwarding.end();
        std::cout << names[link.a] << " -- " << names[link.b] << "  " << std::setw(6)
                  << std::setprecision(0) << link.bandwidth_mbps << " Mbps  cost="
                  << prefix::effective_link_cost(link) << "  "
                  << (link.vlan == 0 ? std::string("trunk") : ("vlan " + std::to_string(link.vlan)))
                  << "  " << (forwarding ? "FORWARDING" : "BLOCKED") << "\n";
    }
    std::cout << "total forwarding cost = " << stp.total_cost << "\n";
    std::cout << std::setprecision(2) << std::boolalpha;
    std::cout << "VLAN 10: A<->C = " << prefix::vlan_connected(4, links, stp, 10, 0, 2)
              << ", A<->D = " << prefix::vlan_connected(4, links, stp, 10, 0, 3) << "\n";
    std::cout << "VLAN 20: A<->C = " << prefix::vlan_connected(4, links, stp, 20, 0, 2)
              << ", A<->D = " << prefix::vlan_connected(4, links, stp, 20, 0, 3) << "\n";
    return 0;
}

int run_users(int argc, char** argv) {
    if (argc < 4) {
        std::cerr << "error: usage: users add <file> <name> <password> [iterations] | users list <file>\n";
        return 2;
    }
    const std::string action = argv[2];
    const std::string path = argv[3];
    prefix::UserStore users;
    std::string error;
    std::ifstream probe(path, std::ios::binary);
    const bool exists = probe.good();
    probe.close();
    if (exists && !prefix::load_users_file(path, users, &error)) {
        std::cerr << "error: " << error << "\n";
        return 1;
    }
    if (action == "list") {
        if (argc != 4) {
            std::cerr << "error: usage: users list <file>\n";
            return 2;
        }
        std::cout << "users in " << path << ": " << users.size() << "\n";
        for (const auto& entry : users) {
            std::cout << "  " << entry.first << " (iterations=" << entry.second.iterations << ")\n";
        }
        return 0;
    }
    if (action == "add") {
        if (argc != 6 && argc != 7) {
            std::cerr << "error: usage: users add <file> <name> <password> [iterations]\n";
            return 2;
        }
        std::uint32_t iterations = 10000;
        if (argc == 7) {
            std::uint64_t parsed = 0;
            if (!parse_u64(argv[6], parsed) || parsed == 0 || parsed > 10000000ULL) {
                std::cerr << "error: iterations must be an integer in [1, 10000000]\n";
                return 2;
            }
            iterations = static_cast<std::uint32_t>(parsed);
        }
        if (!prefix::add_user(users, argv[4], argv[5], iterations, &error)) {
            std::cerr << "error: " << error << "\n";
            return 1;
        }
        if (!prefix::save_users_file(path, users, &error)) {
            std::cerr << "error: " << error << "\n";
            return 1;
        }
        std::cout << "added user '" << argv[4] << "' to " << path << " (PBKDF2-HMAC-SHA256, "
                  << iterations << " iterations)\n";
        return 0;
    }
    std::cerr << "error: unknown users action: " << action << "\n";
    return 2;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        print_usage(argv[0]);
        return 1;
    }
    const std::string command = argv[1];
    if (command == "help" || command == "--help" || command == "-h") {
        print_usage(argv[0]);
        return 0;
    }
    try {
        if (command == "mmpp") {
            return run_mmpp(argc, argv);
        }
        if (command == "chi-square") {
            return run_chi_square(argc, argv);
        }
        if (command == "zipf") {
            return run_zipf(argc, argv);
        }
        if (command == "dns") {
            return run_dns();
        }
        if (command == "cdn") {
            return run_cdn(argc, argv);
        }
        if (command == "ipv6") {
            return run_ipv6();
        }
        if (command == "stp") {
            return run_stp();
        }
        if (command == "users") {
            return run_users(argc, argv);
        }
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
    std::cerr << "error: unknown command " << command << "\n";
    print_usage(argv[0]);
    return 2;
}
