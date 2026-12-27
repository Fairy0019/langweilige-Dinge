#include "packet_runner/engine.hpp"
#include "packet_runner/i18n.hpp"
#include "packet_runner/network.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace {

using packet_runner::tr;

struct Options {
    std::uint64_t seed = 42;
    int layers = 4;
    int extra_edges = 2;
    int ttl = 12;
    std::uint64_t simulate_runs = 0;
};

std::string percent_text(double probability) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(1) << (probability * 100.0) << "%";
    return out.str();
}

std::string node_label(const packet_runner::Network& network, int node_id) {
    if (node_id < 0 || node_id >= static_cast<int>(network.nodes.size())) {
        return "?";
    }
    const packet_runner::Node& node = network.nodes[static_cast<std::size_t>(node_id)];
    return node.name + " (" + packet_runner::format_ipv4(node.ip) + ")";
}

std::string node_name(const packet_runner::Network& network, int node_id) {
    if (node_id < 0 || node_id >= static_cast<int>(network.nodes.size())) {
        return "?";
    }
    return network.nodes[static_cast<std::size_t>(node_id)].name;
}

std::string status_text(packet_runner::RunStatus status) {
    switch (status) {
    case packet_runner::RunStatus::InProgress:
        return tr("in progress", "进行中");
    case packet_runner::RunStatus::Delivered:
        return tr("delivered", "送达");
    case packet_runner::RunStatus::LostPacket:
        return tr("lost packet", "丢包");
    case packet_runner::RunStatus::TtlExpired:
        return tr("TTL expired", "TTL 耗尽");
    }
    return "?";
}

void print_usage(const char* program) {
    std::cout << tr("Usage: ", "用法：") << program << tr(" [options]\n", " [选项]\n")
              << "\n"
              << tr("You are a data packet. Travel from src to dst through a random network\n"
                    "without losing the packet or running out of TTL.\n\n",
                    "你是一个数据包，要在随机生成的网络中从 src 走到 dst，\n"
                    "途中不能丢包，也不能把 TTL 耗尽。\n\n")
              << tr("Options:\n", "选项：\n")
              << tr("  --lang <en|zh>      output language (default: system UI language; env PREFIX_LANG)\n",
                    "  --lang <en|zh>      输出语言（默认跟随系统界面语言；也可用环境变量 PREFIX_LANG）\n")
              << tr("  --seed <N>          RNG seed (default 42); same seed = same network and events\n",
                    "  --seed <N>          随机种子（默认 42）；相同种子得到相同网络和事件\n")
              << tr("  --layers <N>        router layers, 2..8 (default 4)\n",
                    "  --layers <N>        路由器层数，范围 2..8（默认 4）\n")
              << tr("  --extra-edges <N>   extra cross links, 0..8 (default 2)\n",
                    "  --extra-edges <N>   额外横向链路数，范围 0..8（默认 2）\n")
              << tr("  --ttl <N>           initial TTL, 1..100 (default 12)\n",
                    "  --ttl <N>           初始 TTL，范围 1..100（默认 12）\n")
              << tr("  --simulate <N>      non-interactive Monte Carlo: follow routing tables N times\n",
                    "  --simulate <N>      非交互蒙特卡洛：按路由表走 N 局并统计结果\n")
              << tr("  --help              show this help\n", "  --help              显示本帮助\n");
}

void print_guide(const packet_runner::Network& network, const Options& options) {
    std::cout << "\n" << tr("================ PACKET RUNNER GUIDE ================\n",
                            "================ 数据包 Roguelike 快速指南 ================\n")
              << tr("Goal: you are a packet at src; reach dst before TTL runs out and before a link drops you.\n",
                    "目标：你是源主机 src 发出的一个数据包，要在 TTL 耗尽或链路丢包之前到达目的主机 dst。\n")
              << tr("Each hop: TTL -1. An extra congestion event costs another TTL; a packet-loss event ends the run immediately.\n",
                    "每跳基础消耗 1 点 TTL。遇到“链路拥塞”额外再扣 1 点 TTL；遇到“随机丢包”立即失败。\n")
              << tr("At each router, look at its routing table (prefix trie). The longest prefix match (LPM) for the destination /24\n"
                    "is marked as the recommended next hop. Following it is the safest shortest route, but you may try any neighbour.\n",
                    "每到一个路由器，可以看它的路由表（前缀树）。对目的地址做最长前缀匹配（LPM）得到“推荐下一跳”；\n"
                    "跟着推荐走是最短的安全路线，但你也可以选任意相邻节点冒险（比如绕开高丢包链路）。\n")
              << tr("Useful commands:\n", "常用命令：\n")
              << tr("  look                 show current node, TTL, neighbours and routing table\n",
                    "  look                显示当前位置、TTL、邻居和当前路由器路由表\n")
              << tr("  go <index|name>     move to a neighbour (e.g. go 1 or go r3)\n",
                    "  go <编号|名字>      移动到相邻节点（例如 go 1 或 go r3）\n")
              << tr("  table                show only the current router's routing table + LPM\n",
                    "  table               只看当前路由器的路由表和最长前缀匹配结果\n")
              << tr("  auto                 keep taking the recommended next hop until the run ends\n",
                    "  auto                一直按推荐下一跳自动走，直到本局结束\n")
              << tr("  new [seed]           generate a new network and start a new run\n",
                    "  new [种子]           生成一张新网络并开始新一局\n")
              << tr("  language [en|zh]     toggle/set UI language\n",
                    "  language [en|zh]     切换/设置界面语言\n")
              << tr("  guide / help / quit  this guide / command list / exit\n",
                    "  guide / help / quit  本指南 / 命令列表 / 退出\n")
              << tr("Current settings: seed=", "当前设置：种子=") << options.seed
              << tr(", layers=", "，层数=") << network.layers << tr(", routers=", "，路由器=")
              << network.router_count() << tr(", TTL=", "，TTL=") << options.ttl
              << tr(".\n", "。\n")
              << "=====================================================\n\n";
}

void print_help() {
    std::cout << tr("Commands:\n"
                    "  look / status        show current state, neighbours and routing table\n"
                    "  go <index|name>      move to an adjacent node\n"
                    "  table                show the current router's routing table and LPM result\n"
                    "  auto                 follow the recommended next hop until the run ends\n"
                    "  new [seed]           new network and new run\n"
                    "  guide                how to play\n"
                    "  language [en|zh]     toggle/set language\n"
                    "  help                 show this help\n"
                    "  quit                 exit\n",
                    "命令：\n"
                    "  look / status        查看当前位置、邻居和路由表\n"
                    "  go <编号|名字>       移动到相邻节点\n"
                    "  table                只查看当前路由器的路由表与 LPM 结果\n"
                    "  auto                 按推荐下一跳自动走完本局\n"
                    "  new [种子]           生成新网络并开始新一局\n"
                    "  guide                查看玩法说明\n"
                    "  language [en|zh]     切换/设置语言\n"
                    "  help                 显示本帮助\n"
                    "  quit                 退出\n");
}

void print_overview(const packet_runner::Network& network, const Options& options) {
    std::cout << tr("== Packet Runner / 数据包 Roguelike ==\n", "== Packet Runner / 数据包 Roguelike ==\n")
              << tr("Seed ", "种子 ") << options.seed << tr(" | layers ", " | 层数 ") << network.layers
              << tr(" | nodes ", " | 节点 ") << network.nodes.size() << tr(" (routers ", "（路由器 ")
              << network.router_count() << tr("), links ", "），链路 ") << network.edges.size()
              << tr(" | TTL ", " | 初始 TTL ") << options.ttl << "\n"
              << tr("You are at ", "你当前在 ") << node_label(network, network.source)
              << tr(", destination is ", "，目的地是 ") << node_label(network, network.destination) << "\n";
}

void print_routing_table(const packet_runner::Network& network, int node_id) {
    const packet_runner::Node& node = network.nodes[static_cast<std::size_t>(node_id)];
    if (node.kind != packet_runner::NodeKind::Router) {
        std::cout << tr("This is a host (no routing table). Pick an adjacent router.\n",
                        "这是主机，没有路由表；请选择相邻的路由器。\n");
        return;
    }
    const packet_runner::RoutingTrie& table = network.routing_tables[static_cast<std::size_t>(node_id)];
    std::cout << tr("Routing table of ", "路由表（") << node.name << tr(" (longest prefix first):\n",
                                                                         "，按前缀长度从长到短）：\n");
    for (const packet_runner::RoutingEntry& entry : table.entries()) {
        std::cout << "  " << std::left << std::setw(18) << packet_runner::format_prefix(entry.prefix)
                  << " -> " << node_name(network, entry.next_hop) << "\n";
    }
    const int lpm = table.longest_match(network.destination_ip);
    std::cout << tr("LPM(", "最长前缀匹配(") << packet_runner::format_ipv4(network.destination_ip)
              << tr(") -> ", ") -> ") << (lpm >= 0 ? node_name(network, lpm) : "?")
              << tr("  [recommended next hop]\n", "  [推荐下一跳]\n");
}

void print_look(const packet_runner::Run& run) {
    const packet_runner::Network& network = run.network();
    const int current = run.current();
    const packet_runner::Node& node = network.nodes[static_cast<std::size_t>(current)];
    std::cout << "\n[" << tr("position", "位置") << "] " << node_label(network, current)
              << "  TTL=" << run.ttl() << tr("  hops=", "  跳数=") << run.hops();
    if (node.kind == packet_runner::NodeKind::Router) {
        std::cout << "\n";
        print_routing_table(network, current);
    } else if (current == network.source) {
        std::cout << tr("\nSource host: no routing table; choose an adjacent router.\n",
                        "\n源主机：没有路由表，请选择相邻的路由器出发。\n");
    } else {
        std::cout << "\n";
    }

    if (run.finished()) {
        return;
    }
    const std::vector<int> neighbours = network.neighbors(current);
    const int recommended = run.recommended_next_hop();
    std::cout << tr("Neighbours (use 'go <index>' or 'go <name>'):\n", "邻居（输入 go <编号> 或 go <名字>）：\n");
    for (std::size_t i = 0; i < neighbours.size(); ++i) {
        const int neighbour = neighbours[i];
        const packet_runner::Edge* edge = network.find_edge(current, neighbour);
        std::cout << "  [" << (i + 1) << "] " << std::left << std::setw(20) << node_label(network, neighbour)
                  << tr(" loss ", " 丢包 ") << std::setw(6) << percent_text(edge != nullptr ? edge->loss_prob : 0.0)
                  << tr(" congestion ", " 拥塞 ") << std::setw(6)
                  << percent_text(edge != nullptr ? edge->congestion_prob : 0.0);
        if (neighbour == recommended) {
            std::cout << tr("  <- recommended", "  <- 推荐下一跳");
        }
        std::cout << "\n";
    }
    std::cout << tr("Commands: go <index|name> | look | table | auto | guide | new | language | quit\n",
                    "可用命令：go <编号|名字> | look | table | auto | guide | new | language | quit\n");
}

void print_step(const packet_runner::Run& run, const packet_runner::MoveOutcome& outcome) {
    const packet_runner::Network& network = run.network();
    std::cout << "\n--> " << node_name(network, outcome.from) << " -> " << node_name(network, outcome.to)
              << tr(" (hop ", "（第 ") << outcome.hop << tr(")", " 跳）") << "\n";
    if (outcome.congestion) {
        std::cout << tr("    event: link congestion -> extra -1 TTL\n",
                        "    事件：链路拥塞 -> 额外 -1 TTL\n");
    }
    if (outcome.lost) {
        std::cout << tr("    event: random packet loss -> the packet is lost!\n",
                        "    事件：随机丢包 -> 数据包丢失！\n");
    }
    std::cout << "    TTL: " << outcome.ttl_before << " -> " << outcome.ttl_after << "\n";
    if (!outcome.lost && outcome.ttl_after <= 0 && outcome.status == packet_runner::RunStatus::TtlExpired) {
        std::cout << tr("    TTL reached 0 -> dropped by the router.\n",
                        "    TTL 归零 -> 被路由器丢弃。\n");
    }
    if (outcome.status == packet_runner::RunStatus::Delivered) {
        std::cout << tr("    Destination reached!\n", "    到达目的主机！\n");
    }
}

void print_summary(const packet_runner::Run& run) {
    const packet_runner::Network& network = run.network();
    std::cout << "\n================ " << tr("RUN RESULT", "本局结果") << " ================\n";
    std::cout << tr("Result     : ", "结果       : ") << status_text(run.status()) << "\n";
    std::cout << tr("Path       : ", "路径       : ");
    for (std::size_t i = 0; i < run.path().size(); ++i) {
        if (i > 0) {
            std::cout << " -> ";
        }
        std::cout << node_name(network, run.path()[i]);
    }
    std::cout << "\n";
    std::cout << tr("Hops       : ", "经过跳数   : ") << run.hops() << "\n";
    std::cout << tr("TTL left   : ", "剩余 TTL   : ") << run.ttl() << "\n";
    std::cout << tr("Score      : ", "得分       : ") << run.score() << "\n";
    if (run.events().empty()) {
        std::cout << tr("Events     : none\n", "随机事件   : 无\n");
    } else {
        std::cout << tr("Events     :\n", "随机事件   :\n");
        for (const packet_runner::RunEvent& event : run.events()) {
            std::cout << "  " << tr("hop ", "第 ") << event.hop << tr(": ", " 跳：")
                      << node_name(network, event.from) << " -> " << node_name(network, event.to) << "  "
                      << (event.kind == packet_runner::EventKind::Congestion
                              ? tr("congestion (-1 TTL)", "链路拥塞（额外 -1 TTL）")
                              : tr("packet loss", "随机丢包"))
                      << tr(", TTL left ", "，剩余 TTL ") << event.ttl_after << "\n";
        }
    }
    std::cout << tr("Type 'new' for another random network, or 'quit' to exit.\n",
                    "输入 new 再开一局（换一张随机网络），或输入 quit 退出。\n");
}

int parse_int(const std::string& text, int& out) {
    try {
        std::size_t pos = 0;
        const int value = std::stoi(text, &pos, 10);
        if (pos != text.size()) {
            return 0;
        }
        out = value;
        return 1;
    } catch (const std::exception&) {
        return 0;
    }
}

int parse_u64(const std::string& text, std::uint64_t& out) {
    try {
        std::size_t pos = 0;
        const unsigned long long value = std::stoull(text, &pos, 10);
        if (pos != text.size()) {
            return 0;
        }
        out = static_cast<std::uint64_t>(value);
        return 1;
    } catch (const std::exception&) {
        return 0;
    }
}

void print_simulation(const packet_runner::Network& network, const Options& options) {
    const packet_runner::SimulationSummary summary =
        packet_runner::simulate_recommended(network, static_cast<int>(options.simulate_runs), options.seed, options.ttl);
    print_overview(network, options);
    std::cout << "\n" << tr("== Monte Carlo: always follow the routing table ==\n",
                            "== 蒙特卡洛模拟：始终跟随路由表 ==\n");
    std::cout << tr("Runs                 : ", "模拟局数             : ") << summary.runs << "\n";
    std::cout << std::fixed << std::setprecision(2);
    std::cout << tr("Delivered            : ", "送达                 : ") << summary.delivered << " ("
              << (summary.delivery_rate() * 100.0) << "%)\n";
    std::cout << tr("Lost packet          : ", "丢包                 : ") << summary.lost_packet << " ("
              << (summary.runs > 0 ? 100.0 * summary.lost_packet / summary.runs : 0.0) << "%)\n";
    std::cout << tr("TTL expired          : ", "TTL 耗尽             : ") << summary.ttl_expired << " ("
              << (summary.runs > 0 ? 100.0 * summary.ttl_expired / summary.runs : 0.0) << "%)\n";
    std::cout << tr("Avg hops (delivered) : ", "送达局平均跳数       : ") << summary.avg_hops_delivered() << "\n";
    std::cout << tr("Avg TTL left         : ", "送达局平均剩余 TTL   : ") << summary.avg_remaining_ttl() << "\n";
    std::cout << tr("Congestion events    : ", "拥塞事件总数         : ") << summary.congestion_events
              << tr(" (per run ", "（每局 ") << (summary.runs > 0 ? static_cast<double>(summary.congestion_events) / summary.runs : 0.0)
              << tr(")\n", "）\n");
    std::cout << tr("Packet-loss events   : ", "丢包事件总数         : ") << summary.packet_loss_events
              << tr(" (per run ", "（每局 ")
              << (summary.runs > 0 ? static_cast<double>(summary.packet_loss_events) / summary.runs : 0.0)
              << tr(")\n", "）\n");
}

} // namespace

int main(int argc, char** argv) {
    std::vector<std::string> args;
    try {
        args = packet_runner::initialize_language(argc, argv);
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 2;
    }
    packet_runner::setup_console_utf8();

    Options options;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& arg = args[i];
        if (arg == "--help" || arg == "-h") {
            print_usage(argv[0]);
            return 0;
        }
        if (arg == "--seed") {
            if (i + 1 >= args.size() || !parse_u64(args[++i], options.seed)) {
                std::cerr << tr("error: --seed requires a non-negative integer\n", "错误：--seed 需要一个非负整数\n");
                return 2;
            }
        } else if (arg == "--layers") {
            if (i + 1 >= args.size() || !parse_int(args[++i], options.layers) || options.layers < 2 ||
                options.layers > 8) {
                std::cerr << tr("error: --layers requires an integer in [2, 8]\n", "错误：--layers 需要 2 到 8 的整数\n");
                return 2;
            }
        } else if (arg == "--extra-edges") {
            if (i + 1 >= args.size() || !parse_int(args[++i], options.extra_edges) || options.extra_edges < 0 ||
                options.extra_edges > 8) {
                std::cerr << tr("error: --extra-edges requires an integer in [0, 8]\n",
                                "错误：--extra-edges 需要 0 到 8 的整数\n");
                return 2;
            }
        } else if (arg == "--ttl") {
            if (i + 1 >= args.size() || !parse_int(args[++i], options.ttl) || options.ttl < 1 || options.ttl > 100) {
                std::cerr << tr("error: --ttl requires an integer in [1, 100]\n", "错误：--ttl 需要 1 到 100 的整数\n");
                return 2;
            }
        } else if (arg == "--simulate") {
            if (i + 1 >= args.size() || !parse_u64(args[++i], options.simulate_runs) || options.simulate_runs == 0 ||
                options.simulate_runs > 10000000ULL) {
                std::cerr << tr("error: --simulate requires an integer in [1, 10000000]\n",
                                "错误：--simulate 需要 1 到 10000000 的整数\n");
                return 2;
            }
        } else {
            std::cerr << tr("error: unknown option ", "错误：未知选项 ") << arg << "\n";
            print_usage(argv[0]);
            return 2;
        }
    }

    try {
        if (options.simulate_runs > 0) {
            const packet_runner::Network network = packet_runner::generate_network(
                packet_runner::NetworkOptions{options.layers, options.extra_edges, options.seed});
            print_simulation(network, options);
            return 0;
        }

        print_guide(packet_runner::generate_network(
                        packet_runner::NetworkOptions{options.layers, options.extra_edges, options.seed}),
                    options);

        bool regenerate = true;
        while (regenerate) {
            regenerate = false;
            const std::uint64_t network_seed = options.seed;
            packet_runner::Network network = packet_runner::generate_network(
                packet_runner::NetworkOptions{options.layers, options.extra_edges, network_seed});
            packet_runner::Run run(network, network_seed, options.ttl);
            print_overview(network, options);
            print_look(run);
            bool ask_new = false;
            std::string line;
            while (!ask_new) {
                std::cout << "\n"
                          << (run.finished() ? tr("runner(new/quit)> ", "runner（new/quit）> ") : "runner> ")
                          << std::flush;
                if (!std::getline(std::cin, line)) {
                    return 0;
                }
                std::istringstream input(line);
                std::string command;
                input >> command;
                if (command.empty()) {
                    continue;
                }
                if (command == "quit" || command == "exit") {
                    return 0;
                }
                if (command == "language" || command == "lang") {
                    std::string value;
                    input >> value;
                    if (value.empty()) {
                        packet_runner::set_language(packet_runner::language() == packet_runner::Language::Chinese
                                                        ? packet_runner::Language::English
                                                        : packet_runner::Language::Chinese);
                    } else {
                        packet_runner::Language parsed = packet_runner::Language::English;
                        if (!packet_runner::parse_language(value, parsed)) {
                            std::cout << tr("usage: language [en|zh] (no argument toggles the language)\n",
                                            "用法：language [en|zh]（不带参数则在中英文之间切换）\n");
                            continue;
                        }
                        packet_runner::set_language(parsed);
                    }
                    std::cout << tr("Language switched to English. Type 'guide' for the guide.\n",
                                    "语言已切换为中文。输入 guide 查看玩法说明。\n");
                    continue;
                }
                if (command == "help") {
                    print_help();
                    continue;
                }
                if (command == "guide") {
                    print_guide(network, options);
                    continue;
                }
                if (command == "look" || command == "status") {
                    if (run.finished()) {
                        print_summary(run);
                    } else {
                        print_look(run);
                    }
                    continue;
                }
                if (command == "table") {
                    print_routing_table(network, run.current());
                    continue;
                }
                if (command == "new") {
                    std::string seed_text;
                    if (input >> seed_text) {
                        std::uint64_t new_seed = 0;
                        if (!parse_u64(seed_text, new_seed)) {
                            std::cout << tr("usage: new [seed]\n", "用法：new [种子]\n");
                            continue;
                        }
                        options.seed = new_seed;
                    } else {
                        ++options.seed;
                    }
                    std::cout << tr("New network with seed ", "新网络，种子 ") << options.seed << "\n\n";
                    ask_new = true;
                    regenerate = true;
                    continue;
                }
                if (command == "auto") {
                    if (run.finished()) {
                        print_summary(run);
                        continue;
                    }
                    for (int guard = 0; guard < 1000 && !run.finished(); ++guard) {
                        const packet_runner::MoveOutcome outcome = run.move_recommended();
                        if (!outcome.moved) {
                            break;
                        }
                        print_step(run, outcome);
                    }
                    print_summary(run);
                    continue;
                }
                if (command == "go") {
                    if (run.finished()) {
                        std::cout << tr("This run is over. Type 'new' or 'quit'.\n",
                                        "本局已结束，输入 new 开始新一局或 quit 退出。\n");
                        continue;
                    }
                    std::string target;
                    if (!(input >> target)) {
                        std::cout << tr("usage: go <index|name>\n", "用法：go <编号|名字>\n");
                        continue;
                    }
                    const std::vector<int> neighbours = network.neighbors(run.current());
                    int next_node = -1;
                    std::uint64_t index = 0;
                    if (parse_u64(target, index)) {
                        if (index >= 1 && index <= neighbours.size()) {
                            next_node = neighbours[static_cast<std::size_t>(index - 1)];
                        }
                    } else {
                        const int by_name = network.find_node(target);
                        if (by_name >= 0 && std::find(neighbours.begin(), neighbours.end(), by_name) != neighbours.end()) {
                            next_node = by_name;
                        }
                    }
                    if (next_node < 0) {
                        std::cout << tr("error: not a neighbour: ", "错误：不是相邻节点：") << target
                                  << tr(" (type 'look' to see neighbours)\n", "（输入 look 查看邻居）\n");
                        continue;
                    }
                    const packet_runner::MoveOutcome outcome = run.move_to(next_node);
                    if (!outcome.moved) {
                        std::cout << tr("error: cannot move there\n", "错误：无法移动到该节点\n");
                        continue;
                    }
                    print_step(run, outcome);
                    if (run.finished()) {
                        print_summary(run);
                    } else {
                        print_look(run);
                    }
                    continue;
                }
                std::cout << tr("unknown command: ", "未知命令：") << command
                          << tr(" (type 'help' for commands)\n", "（输入 help 查看命令）\n");
            }
        }
    } catch (const std::exception& e) {
        std::cerr << tr("error: ", "错误：") << e.what() << "\n";
        return 1;
    }
    return 0;
}
