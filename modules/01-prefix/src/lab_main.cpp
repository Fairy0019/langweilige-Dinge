#include "prefix/auth.hpp"
#include "prefix/domain_tree.hpp"
#include "prefix/i18n.hpp"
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

using prefix::tr;

void print_usage(const char* program) {
    std::cout << tr("Usage: ", "用法：") << program << tr(" <command> [args]\n", " <子命令> [参数]\n")
              << "\n"
              << tr("Global option: --lang <en|zh>  output language (or env PREFIX_LANG)\n\n",
                    "全局选项：--lang <en|zh>  输出语言（也可用环境变量 PREFIX_LANG）\n\n")
              << tr("Commands:\n", "子命令：\n")
              << tr("  mmpp <low_pps> <high_pps> <q_low_to_high> <q_high_to_low> <samples> <seed>\n"
                    "      compare the analytic MMPP average rate with simulation\n",
                    "  mmpp <低速率> <高速率> <低→高转移率> <高→低转移率> <样本数> <种子>\n"
                    "      对比 MMPP 理论平均速率与模拟平均速率\n")
              << tr("  chi-square <bins> <samples> <seed>\n"
                    "      chi-square uniformity test on mt19937_64 draws\n",
                    "  chi-square <桶数> <样本数> <种子>\n"
                    "      对 mt19937_64 做卡方均匀性检验\n")
              << tr("  zipf <exponent> <ranks> <samples> <seed>\n"
                    "      compare theoretical Zipf weights with sampled frequencies\n",
                    "  zipf <指数> <排名数> <样本数> <种子>\n"
                    "      对比 Zipf 理论权重与经验频率\n")
              << tr("  dns\n"
                    "      resolve names in a small DNS-style domain tree (exact + wildcard)\n",
                    "  dns\n"
                    "      在小 DNS 域名树上演示精确解析与通配符解析\n")
              << tr("  cdn <capacity> <objects> <requests> <zipf_exponent> <seed>\n"
                    "      simulate an LRU cache over a Zipf request stream\n",
                    "  cdn <缓存容量> <对象数> <请求数> <Zipf指数> <种子>\n"
                    "      在 Zipf 请求流上模拟 LRU 缓存命中率\n")
              << tr("  ipv6\n"
                    "      longest-prefix match demo on a 128-bit IPv6 prefix trie\n",
                    "  ipv6\n"
                    "      128 位 IPv6 前缀树最长前缀匹配演示\n")
              << tr("  stp\n"
                    "      STP spanning tree (Kruskal + union-find) and VLAN reachability demo\n",
                    "  stp\n"
                    "      STP 生成树（Kruskal + 并查集）与 VLAN 可达性演示\n")
              << tr("  users add <file> <name> <password> [iterations]\n"
                    "      add a user (PBKDF2-HMAC-SHA256) to a users file for prefix_server --users\n",
                    "  users add <文件> <用户名> <密码> [迭代次数]\n"
                    "      向用户文件添加账号（PBKDF2-HMAC-SHA256），供 prefix_server --users 使用\n")
              << tr("  users list <file>\n"
                    "      list users in a users file\n",
                    "  users list <文件>\n"
                    "      列出用户文件中的账号\n")
              << tr("  help\n", "  help\n");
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
        std::cerr << tr("error: usage: mmpp <low_pps> <high_pps> <q_low_to_high> <q_high_to_low> <samples> <seed>\n",
                        "错误：用法：mmpp <低速率> <高速率> <低→高转移率> <高→低转移率> <样本数> <种子>\n");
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
        std::cerr << tr("error: invalid mmpp arguments\n", "错误：mmpp 参数无效\n");
        return 2;
    }
    if (!(q_low_to_high + q_high_to_low > 0.0)) {
        std::cerr << tr("error: q_low_to_high + q_high_to_low must be positive\n",
                        "错误：q_low_to_high + q_high_to_low 必须大于 0\n");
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
    std::cout << "MMPP: " << tr("low=", "低速率=") << low << " pps, " << tr("high=", "高速率=") << high
              << " pps, q_low_to_high=" << q_low_to_high << "/s, q_high_to_low=" << q_high_to_low << "/s\n";
    std::cout << std::setprecision(4) << tr("pi_high (analytic)  : ", "高状态占比（理论） : ") << pi_high << "\n";
    std::cout << std::setprecision(2) << tr("avg rate (analytic) : ", "平均速率（理论）   : ") << analytic_rate << " pps\n";
    std::cout << tr("avg rate (simulated): ", "平均速率（模拟）   : ") << simulated_rate << " pps\n";
    std::cout << tr("relative error      : ", "相对误差           : ") << relative_error << "%\n";
    return 0;
}

int run_chi_square(int argc, char** argv) {
    if (argc != 5) {
        std::cerr << tr("error: usage: chi-square <bins> <samples> <seed>\n",
                        "错误：用法：chi-square <桶数> <样本数> <种子>\n");
        return 2;
    }
    std::uint64_t bins = 0;
    std::uint64_t samples = 0;
    std::uint64_t seed = 0;
    if (!parse_u64(argv[2], bins) || bins < 2 || bins > 1000000 || !parse_u64(argv[3], samples) ||
        samples == 0 || !parse_u64(argv[4], seed)) {
        std::cerr << tr("error: invalid chi-square arguments\n", "错误：chi-square 参数无效\n");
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
    std::cout << tr("Chi-square uniformity test: bins=", "卡方均匀性检验：桶数=") << bins
              << tr(", samples=", "，样本数=") << samples << tr(", seed=", "，种子=") << seed << "\n";
    std::cout << tr("statistic = ", "统计量 = ") << result.statistic << ", df = " << result.degrees_of_freedom
              << ", p-value = " << result.p_value << "\n";
    std::cout << tr("verdict   = ", "结论       = ")
              << (result.uniform_at_5pct
                      ? tr("consistent with uniform (fail to reject at alpha=0.05)",
                           "与均匀分布一致（alpha=0.05 下不拒绝原假设）")
                      : tr("not uniform at alpha=0.05", "alpha=0.05 下拒绝均匀分布"))
              << "\n";
    return 0;
}

int run_zipf(int argc, char** argv) {
    if (argc != 6) {
        std::cerr << tr("error: usage: zipf <exponent> <ranks> <samples> <seed>\n",
                        "错误：用法：zipf <指数> <排名数> <样本数> <种子>\n");
        return 2;
    }
    double exponent = 0.0;
    std::uint64_t ranks = 0;
    std::uint64_t samples = 0;
    std::uint64_t seed = 0;
    if (!parse_double(argv[2], exponent) || exponent < 0.0 || !parse_u64(argv[3], ranks) ||
        ranks == 0 || ranks > 10000 || !parse_u64(argv[4], samples) || samples == 0 ||
        !parse_u64(argv[5], seed)) {
        std::cerr << tr("error: invalid zipf arguments\n", "错误：zipf 参数无效\n");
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
    std::cout << tr("Zipf destinations: exponent=", "Zipf 目的分布：指数=") << exponent
              << tr(", ranks=", "，排名数=") << ranks << tr(", samples=", "，样本数=") << samples
              << tr(", seed=", "，种子=") << seed << "\n";
    std::cout << tr("rank  theoretical  empirical  count\n", "排名   理论概率    经验频率     次数\n");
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

    std::cout << tr("DNS domain tree demo (", "DNS 域名树演示（") << tree.size() << tr(" records)\n", " 条记录）\n");
    for (const char* query : queries) {
        const std::optional<std::string> exact = tree.exact_lookup(query);
        if (exact.has_value()) {
            std::cout << std::left << std::setw(26) << query << tr(" exact    -> ", " 精确匹配 -> ") << *exact << "\n";
            continue;
        }
        const std::optional<std::string> resolved = tree.resolve(query);
        if (resolved.has_value()) {
            std::cout << std::left << std::setw(26) << query << tr(" wildcard -> ", " 通配符   -> ") << *resolved << "\n";
        } else {
            std::cout << std::left << std::setw(26) << query << tr(" NXDOMAIN\n", " 不存在（NXDOMAIN）\n");
        }
    }
    return 0;
}

int run_cdn(int argc, char** argv) {
    if (argc != 7) {
        std::cerr << tr("error: usage: cdn <capacity> <objects> <requests> <zipf_exponent> <seed>\n",
                        "错误：用法：cdn <缓存容量> <对象数> <请求数> <Zipf指数> <种子>\n");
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
        std::cerr << tr("error: invalid cdn arguments\n", "错误：cdn 参数无效\n");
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
    std::cout << tr("CDN cache simulation (LRU, hash map + doubly linked list)\n",
                    "CDN 缓存模拟（LRU：哈希表 + 双向链表）\n");
    std::cout << tr("objects=", "对象数=") << objects << tr(", requests=", "，请求数=") << requests
              << tr(", zipf_exponent=", "，Zipf指数=") << std::setprecision(2) << exponent
              << tr(", capacity=", "，缓存容量=") << capacity << tr(", seed=", "，种子=") << seed << "\n";
    std::cout << std::setprecision(2);
    std::cout << tr("LRU hits=", "LRU 命中=") << cache.hits() << tr(", misses=", "，未命中=") << cache.misses()
              << tr(", evictions=", "，淘汰=") << cache.evictions() << "\n";
    std::cout << tr("LRU hit rate                 : ", "LRU 命中率                   : ") << (cache.hit_rate() * 100.0) << "%\n";
    std::cout << tr("top-capacity static oracle   : ", "静态最优（缓存最热 capacity 个）: ") << oracle_hit_rate << "%\n";
    std::cout << tr("no-cache baseline            : 0.00%\n", "无缓存基线                   : 0.00%\n");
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
    std::cout << tr("IPv6 prefix trie demo (", "IPv6 前缀树演示（") << trie.size() << tr(" prefixes)\n", " 条前缀）\n");
    for (const char* address : addresses) {
        const std::optional<prefix::Ipv6> parsed = prefix::parse_ipv6(address);
        if (!parsed.has_value()) {
            std::cout << address << tr(" : INVALID\n", " : 地址非法\n");
            continue;
        }
        const std::optional<std::string> match = trie.longest_match(*parsed);
        std::cout << std::left << std::setw(42) << prefix::format_ipv6(*parsed) << " -> "
                  << (match.has_value() ? *match : tr("<no match>", "<无匹配>")) << "\n";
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

    std::cout << std::fixed << tr("STP demo (Kruskal spanning tree + union-find)\n",
                                  "STP 演示（Kruskal 生成树 + 并查集）\n");
    for (std::size_t i = 0; i < links.size(); ++i) {
        const prefix::SwitchLink& link = links[i];
        const bool forwarding =
            std::find(stp.forwarding.begin(), stp.forwarding.end(), static_cast<int>(i)) != stp.forwarding.end();
        std::cout << names[link.a] << " -- " << names[link.b] << "  " << std::setw(6)
                  << std::setprecision(0) << link.bandwidth_mbps << " Mbps  " << tr("cost=", "代价=")
                  << prefix::effective_link_cost(link) << "  "
                  << (link.vlan == 0 ? tr("trunk", "干道 trunk") : ("VLAN " + std::to_string(link.vlan)))
                  << "  " << (forwarding ? tr("FORWARDING", "转发") : tr("BLOCKED", "阻断")) << "\n";
    }
    std::cout << tr("total forwarding cost = ", "转发链路总代价 = ") << stp.total_cost << "\n";
    std::cout << std::setprecision(2) << std::boolalpha;
    std::cout << "VLAN 10: A<->C = " << prefix::vlan_connected(4, links, stp, 10, 0, 2)
              << ", A<->D = " << prefix::vlan_connected(4, links, stp, 10, 0, 3) << "\n";
    std::cout << "VLAN 20: A<->C = " << prefix::vlan_connected(4, links, stp, 20, 0, 2)
              << ", A<->D = " << prefix::vlan_connected(4, links, stp, 20, 0, 3) << "\n";
    return 0;
}

int run_users(int argc, char** argv) {
    if (argc < 4) {
        std::cerr << tr("error: usage: users add <file> <name> <password> [iterations] | users list <file>\n",
                        "错误：用法：users add <文件> <用户名> <密码> [迭代次数] | users list <文件>\n");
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
        std::cerr << tr("error: ", "错误：") << error << "\n";
        return 1;
    }
    if (action == "list") {
        if (argc != 4) {
            std::cerr << tr("error: usage: users list <file>\n", "错误：用法：users list <文件>\n");
            return 2;
        }
        std::cout << tr("users in ", "用户文件 ") << path << tr(": ", "：共 ") << users.size() << tr(" user(s)\n", " 个用户\n");
        for (const auto& entry : users) {
            std::cout << "  " << entry.first << tr(" (iterations=", "（迭代次数=") << entry.second.iterations << "）\n";
        }
        return 0;
    }
    if (action == "add") {
        if (argc != 6 && argc != 7) {
            std::cerr << tr("error: usage: users add <file> <name> <password> [iterations]\n",
                            "错误：用法：users add <文件> <用户名> <密码> [迭代次数]\n");
            return 2;
        }
        std::uint32_t iterations = 10000;
        if (argc == 7) {
            std::uint64_t parsed = 0;
            if (!parse_u64(argv[6], parsed) || parsed == 0 || parsed > 10000000ULL) {
                std::cerr << tr("error: iterations must be an integer in [1, 10000000]\n",
                                "错误：迭代次数必须是 1 到 10000000 的整数\n");
                return 2;
            }
            iterations = static_cast<std::uint32_t>(parsed);
        }
        if (!prefix::add_user(users, argv[4], argv[5], iterations, &error)) {
            std::cerr << tr("error: ", "错误：") << error << "\n";
            return 1;
        }
        if (!prefix::save_users_file(path, users, &error)) {
            std::cerr << tr("error: ", "错误：") << error << "\n";
            return 1;
        }
        std::cout << tr("added user '", "已添加用户 '") << argv[4] << tr("' to ", "' 到 ") << path
                  << " (PBKDF2-HMAC-SHA256, " << iterations << tr(" iterations)\n", " 次迭代)\n");
        return 0;
    }
    std::cerr << tr("error: unknown users action: ", "错误：未知的 users 操作：") << action << "\n";
    return 2;
}

} // namespace

int main(int argc, char** argv) {
    std::vector<std::string> filtered;
    try {
        filtered = prefix::initialize_language(argc, argv);
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 2;
    }
    prefix::setup_console_utf8();
    std::vector<char*> argv_storage;
    argv_storage.push_back(argv[0]);
    for (std::string& value : filtered) {
        argv_storage.push_back(value.data());
    }
    const int new_argc = static_cast<int>(argv_storage.size());
    char** new_argv = argv_storage.data();

    if (new_argc < 2) {
        print_usage(new_argv[0]);
        return 1;
    }
    const std::string command = new_argv[1];
    if (command == "help" || command == "--help" || command == "-h") {
        print_usage(new_argv[0]);
        return 0;
    }
    try {
        if (command == "mmpp") {
            return run_mmpp(new_argc, new_argv);
        }
        if (command == "chi-square") {
            return run_chi_square(new_argc, new_argv);
        }
        if (command == "zipf") {
            return run_zipf(new_argc, new_argv);
        }
        if (command == "dns") {
            return run_dns();
        }
        if (command == "cdn") {
            return run_cdn(new_argc, new_argv);
        }
        if (command == "ipv6") {
            return run_ipv6();
        }
        if (command == "stp") {
            return run_stp();
        }
        if (command == "users") {
            return run_users(new_argc, new_argv);
        }
    } catch (const std::exception& e) {
        std::cerr << tr("error: ", "错误：") << e.what() << "\n";
        return 1;
    }
    std::cerr << tr("error: unknown command ", "错误：未知子命令 ") << command << "\n";
    print_usage(new_argv[0]);
    return 2;
}
