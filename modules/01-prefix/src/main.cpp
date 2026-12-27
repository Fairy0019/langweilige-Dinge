#include "prefix/i18n.hpp"
#include "prefix/scenario.hpp"
#include "prefix/simulator.hpp"
#include "prefix/stats.hpp"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

namespace {

using prefix::tr;

void print_usage(const char* program) {
    std::cout << tr("Usage: ", "用法：") << program << tr(" [scenario-file] [options]\n", " [场景文件] [选项]\n")
              << "\n"
              << tr("Options:\n", "选项：\n")
              << tr("  --lang <en|zh>   output language (default: system UI language)\n",
                    "  --lang <en|zh>   输出语言（默认跟随系统界面语言）\n")
              << tr("  --packets <N>   number of packets to send (default 2000)\n",
                    "  --packets <N>   发包数量（默认 2000）\n")
              << tr("  --seed <N>      RNG seed (default 42)\n", "  --seed <N>      随机种子（默认 42）\n")
              << tr("  --rate <pps>    override the scenario's Poisson arrival rate\n",
                    "  --rate <pps>    覆盖场景的泊松到达率\n")
              << tr("  --show          print topology, routes and traffic before running\n",
                    "  --show          运行前先打印拓扑、路由和流量配置\n")
              << tr("  --help          show this help\n", "  --help          显示本帮助\n")
              << "\n"
              << tr("Without a scenario file the built-in demo-office scenario is used.\n",
                    "不指定场景文件时使用内置的 demo-office 场景。\n");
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

bool parse_positive_double(const std::string& text, double& out) {
    try {
        std::size_t pos = 0;
        const double value = std::stod(text, &pos);
        if (pos != text.size() || !std::isfinite(value) || !(value > 0.0)) {
            return false;
        }
        out = value;
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

void print_scenario(const prefix::Scenario& scenario) {
    std::cout << "--- " << tr("scenario: ", "场景：") << scenario.name << " ---\n";
    for (const prefix::Node& node : scenario.topology.nodes()) {
        std::cout << (node.kind == prefix::NodeKind::Host ? tr("host   ", "主机   ") : tr("router ", "路由器 ")) << node.name;
        if (node.kind == prefix::NodeKind::Host) {
            std::cout << " " << prefix::format_ipv4(node.ip);
        }
        std::cout << "\n";
    }
    for (const prefix::Link& link : scenario.topology.links()) {
        std::cout << tr("link   ", "链路   ") << scenario.topology.node(link.a).name << " <-> "
                  << scenario.topology.node(link.b).name << tr(" bw=", " 带宽=") << link.bandwidth_mbps
                  << "Mbps" << tr(" latency=", " 时延=") << link.latency_ms << "ms" << tr(" queue=", " 队列=")
                  << link.queue_capacity << "\n";
    }
    for (const prefix::RouteConfig& route : scenario.routes) {
        std::cout << tr("route  ", "路由   ") << scenario.topology.node(route.router).name << " "
                  << prefix::format_prefix(route.prefix) << " -> "
                  << scenario.topology.node(route.next_hop).name << "\n";
    }
    for (const prefix::AclRule& acl : scenario.acls) {
        std::cout << tr("acl    ", "ACL    ") << scenario.topology.node(acl.router).name << " "
                  << (acl.permit ? tr("permit", "允许") : tr("deny", "拒绝")) << " "
                  << prefix::format_prefix(acl.prefix) << "\n";
    }
    for (const prefix::NatRule& nat : scenario.nats) {
        std::cout << "NAT    " << scenario.topology.node(nat.router).name << " "
                  << prefix::format_ipv4(nat.public_ip) << " -> "
                  << scenario.topology.node(nat.inside_host).name << "\n";
    }
    const prefix::TrafficProfile& traffic = scenario.traffic;
    std::cout << tr("traffic ", "流量   ");
    if (traffic.arrival_model == prefix::ArrivalModel::Poisson) {
        std::cout << "arrivals=poisson " << tr("rate=", "速率=") << traffic.rate_pps << " pps";
    } else {
        std::cout << "arrivals=mmpp low=" << traffic.mmpp.low_rate_pps << " pps high="
                  << traffic.mmpp.high_rate_pps << " pps q_low_to_high=" << traffic.mmpp.q_low_to_high
                  << "/s q_high_to_low=" << traffic.mmpp.q_high_to_low << "/s start="
                  << (traffic.mmpp.start_high ? "high" : "low");
    }
    std::cout << tr(", size=", "，包大小=") << traffic.min_size_bytes << ".." << traffic.max_size_bytes
              << tr(" bytes", " 字节");
    if (traffic.flows.empty()) {
        const char* model = "weighted";
        if (traffic.destination_model == prefix::DestinationModel::Uniform) {
            model = "uniform";
        } else if (traffic.destination_model == prefix::DestinationModel::Zipf) {
            model = "zipf";
        }
        std::cout << tr(", dest_model=", "，目的分布=") << model;
        if (traffic.destination_model == prefix::DestinationModel::Zipf) {
            std::cout << "(" << traffic.zipf_exponent << ")";
        }
    } else {
        std::cout << tr(", flows=", "，流数量=") << traffic.flows.size();
    }
    std::cout << "\n---\n";
}

} // namespace

int main(int argc, char** argv) {
    std::vector<std::string> args;
    try {
        args = prefix::initialize_language(argc, argv);
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 2;
    }
    prefix::setup_console_utf8();

    prefix::SimulationOptions options;
    std::optional<std::string> scenario_path;
    bool show = false;

    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& arg = args[i];
        if (arg == "--help" || arg == "-h") {
            print_usage(argv[0]);
            return 0;
        }
        if (arg == "--show") {
            show = true;
        } else if (arg == "--packets") {
            if (i + 1 >= args.size() || !parse_u64(args[++i], options.packets)) {
                std::cerr << tr("error: --packets requires a non-negative integer\n",
                                "错误：--packets 需要一个非负整数\n");
                return 2;
            }
        } else if (arg == "--seed") {
            if (i + 1 >= args.size() || !parse_u64(args[++i], options.seed)) {
                std::cerr << tr("error: --seed requires a non-negative integer\n",
                                "错误：--seed 需要一个非负整数\n");
                return 2;
            }
        } else if (arg == "--rate") {
            if (i + 1 >= args.size() || !parse_positive_double(args[++i], options.rate_override_pps)) {
                std::cerr << tr("error: --rate requires a positive number\n", "错误：--rate 需要一个正数\n");
                return 2;
            }
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << tr("error: unknown option ", "错误：未知选项 ") << arg << "\n";
            print_usage(argv[0]);
            return 2;
        } else if (!scenario_path.has_value()) {
            scenario_path = arg;
        } else {
            std::cerr << tr("error: multiple scenario files given\n", "错误：一次只能指定一个场景文件\n");
            return 2;
        }
    }

    try {
        const prefix::Scenario scenario =
            scenario_path.has_value() ? prefix::load_scenario_file(*scenario_path)
                                      : prefix::parse_scenario(prefix::default_scenario_text());
        if (show) {
            print_scenario(scenario);
        }

        const prefix::SimulationResult result = prefix::run_simulation(scenario, options);
        const double rate = options.rate_override_pps > 0.0 ? options.rate_override_pps
                                                            : scenario.traffic.rate_pps;
        std::cout << tr("Scenario   : ", "场景       : ") << scenario.name << "\n";
        std::cout << tr("Packets    : ", "数据包     : ") << options.packets << tr(" (seed=", "（种子=") << options.seed;
        if (scenario.traffic.arrival_model == prefix::ArrivalModel::Poisson) {
            std::cout << tr(", rate=", "，速率=") << std::fixed << std::setprecision(1) << rate << " pps";
        } else {
            std::cout << ", arrivals=mmpp";
        }
        std::cout << tr(")\n", "）\n");
        std::cout << prefix::format_stats(result.stats);
        std::cout << tr("Simulated  : ", "模拟总时长 : ") << std::fixed << std::setprecision(2)
                  << result.simulated_until_ms << " ms\n";
    } catch (const std::exception& e) {
        std::cerr << tr("error: ", "错误：") << e.what() << "\n";
        return 1;
    }

    return 0;
}
