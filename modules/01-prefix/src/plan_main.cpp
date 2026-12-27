#include "prefix/i18n.hpp"
#include "prefix/level.hpp"
#include "prefix/operations.hpp"
#include "prefix/vlsm.hpp"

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

using prefix::tr;

struct PlanState {
    const prefix::Level& level;
    std::vector<std::optional<prefix::IpPrefix>> chosen;

    explicit PlanState(const prefix::Level& level_ref)
        : level(level_ref), chosen(level_ref.requests.size()) {}

    [[nodiscard]] std::vector<prefix::Allocation> allocations() const {
        std::vector<prefix::Allocation> result;
        for (std::size_t i = 0; i < level.requests.size(); ++i) {
            if (chosen[i].has_value()) {
                result.push_back(prefix::Allocation{level.requests[i].name, *chosen[i]});
            }
        }
        return result;
    }
};

int find_request(const prefix::Level& level, const std::string& name) {
    for (std::size_t i = 0; i < level.requests.size(); ++i) {
        if (level.requests[i].name == name) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void print_help() {
    std::cout << tr("Commands:\n", "命令：\n")
              << tr("  guide                 interactive step-by-step walkthrough (good first step)\n",
                    "  guide                 分步交互导览（第一次玩先敲这个）\n")
              << tr("  list                  show level and current allocations\n",
                    "  list                  显示关卡和当前分配（同 show）\n")
              << tr("  alloc <subnet> <cidr> allocate a prefix, e.g. alloc hq 192.168.0.0/24\n",
                    "  alloc <子网> <cidr>   给子网分配前缀，例如 alloc hq 192.168.0.0/24\n")
              << tr("  unalloc <subnet>      remove an allocation\n",
                    "  unalloc <子网>        删除某个子网的分配\n")
              << tr("  auto                  let the VLSM solver fill an optimal plan\n",
                    "  auto                  让求解器自动填一个最优方案\n")
              << tr("  tree                  draw allocated prefixes as a binary prefix tree\n",
                    "  tree                  画出已分配前缀的二叉树（标注聚合路由）\n")
              << tr("  run                   run the operations simulation (if the level has one)\n",
                    "  run                   只重新运行运营模拟（关卡带 operations 时）\n")
              << tr("  submit                validate, score and run operations if configured\n",
                    "  submit                校验并评分（运营关卡会接着跑流量模拟）\n")
              << tr("  reset                 clear all allocations\n", "  reset                 清空所有分配\n")
              << tr("  language [en|zh]      switch UI language (no argument toggles)\n",
                    "  language [en|zh]      切换界面语言（不带参数则中英文互换）\n")
              << tr("  help                  show this help\n", "  help                  显示本帮助\n")
              << tr("  quit                  exit\n", "  quit                  退出\n");
}

void switch_language_interactive(const std::string& value) {
    if (value.empty()) {
        prefix::set_language(prefix::language() == prefix::Language::Chinese ? prefix::Language::English
                                                                               : prefix::Language::Chinese);
    } else {
        prefix::Language parsed = prefix::Language::English;
        if (!prefix::parse_language(value, parsed)) {
            std::cout << tr("usage: language [en|zh] (no argument toggles the language)\n",
                            "用法：language [en|zh]（不带参数则在中英文之间切换）\n");
            return;
        }
        prefix::set_language(parsed);
    }
    std::cout << tr("Language switched to English. Type 'help' for commands.\n",
                    "语言已切换为中文。输入 help 查看中文命令，输入 guide 看中文导览。\n");
}

void print_operations_summary(const prefix::Level& level) {
    const prefix::OperationsConfig& ops = level.operations;
    if (!ops.enabled) {
        return;
    }
    std::cout << "\n" << tr("Operations: ", "运营配置：") << ops.routers.size()
              << tr(" routers, ", " 台路由器，") << ops.router_links.size()
              << tr(" router links, ", " 条路由器链路，") << ops.attachments.size()
              << tr(" attachments, ", " 条接入链路，") << ops.flows.size() << tr(" flows, routing=", " 条流，routing=")
              << prefix::routing_protocol_name(ops.routing_protocol) << ", ";
    if (ops.arrival_model == prefix::ArrivalModel::Poisson) {
        std::cout << tr("rate=", "速率=") << ops.rate_pps << " pps";
    } else {
        std::cout << "arrivals=mmpp(" << ops.mmpp.low_rate_pps << ".." << ops.mmpp.high_rate_pps
                  << " pps)";
    }
    std::cout << tr(", target p95=", "，目标 p95=") << ops.target_p95_ms
              << tr(" ms, packets=", " ms，数据包=") << ops.default_packets
              << tr(", seed=", "，种子=") << ops.default_seed << "\n";
}

void print_table(const PlanState& state) {
    const prefix::Level& level = state.level;
    const bool zh = prefix::language() == prefix::Language::Chinese;
    const int name_width = zh ? 16 : 14;
    const int prefix_width = zh ? 22 : 20;

    std::cout << tr("Level: ", "关卡：") << level.name << "    " << tr("Base: ", "基地址块：")
              << prefix::format_prefix(level.base_block) << " (" << prefix::prefix_size(level.base_block)
              << tr(" addresses", " 个地址") << ")\n\n";

    std::cout << std::left << std::setw(4) << "#" << std::setw(name_width)
              << tr("Subnet", "子网") << std::right << std::setw(6) << tr("Need", "需求") << "  "
              << std::left << std::setw(prefix_width) << tr("Allocated", "已分配") << std::right
              << std::setw(7) << tr("Usable", "可用") << std::setw(7) << tr("Addrs", "总地址")
              << std::setw(7) << tr("Waste", "浪费") << "  " << std::left << tr("Status", "状态") << "\n";

    for (std::size_t i = 0; i < level.requests.size(); ++i) {
        const prefix::SubnetRequest& request = level.requests[i];
        std::cout << std::left << std::setw(4) << (i + 1) << std::setw(name_width) << request.name
                  << std::right << std::setw(6) << request.required_hosts << "  ";

        if (!state.chosen[i].has_value()) {
            std::cout << std::left << std::setw(prefix_width) << "-" << std::right << std::setw(7) << "-"
                      << std::setw(7) << "-" << std::setw(7) << "-"
                      << "  " << std::left << tr("missing", "未分配") << "\n";
            continue;
        }

        const prefix::IpPrefix& chosen = *state.chosen[i];
        const std::uint64_t usable = prefix::usable_hosts(chosen);
        const std::uint64_t addresses = prefix::prefix_size(chosen);
        const std::uint64_t waste = addresses >= request.required_hosts
                                        ? addresses - request.required_hosts
                                        : 0;

        std::string status = tr("ok", "正常");
        if (!prefix::prefix_contains(level.base_block, chosen)) {
            status = tr("outside base", "超出基地址块");
        } else if (usable < request.required_hosts) {
            status = tr("too small", "容量不足");
        } else {
            for (std::size_t j = 0; j < level.requests.size(); ++j) {
                if (j == i || !state.chosen[j].has_value()) {
                    continue;
                }
                const prefix::IpPrefix& other = *state.chosen[j];
                if (prefix::prefix_contains(chosen, other) || prefix::prefix_contains(other, chosen)) {
                    status = std::string(tr("overlaps ", "与 ")) + level.requests[j].name + tr("", " 重叠");
                    break;
                }
            }
        }

        std::cout << std::left << std::setw(prefix_width) << prefix::format_prefix(chosen) << std::right
                  << std::setw(7) << usable << std::setw(7) << addresses << std::setw(7) << waste
                  << "  " << std::left << status << "\n";
    }
    print_operations_summary(level);
}

void print_report(const PlanState& state) {
    print_table(state);
    std::cout << "\n" << prefix::format_plan_tree(state.level, state.allocations()) << "\n";
    std::cout << prefix::format_score(prefix::score_plan(state.level, state.allocations()));
}

void print_operations(const PlanState& state, const prefix::OperationsOptions& options) {
    const prefix::OperationsReport report =
        prefix::evaluate_operations(state.level, state.allocations(), options);
    std::cout << "\n" << prefix::format_operations_report(report);
}

bool auto_fill(PlanState& state, bool announce) {
    const prefix::VlsmSolution solution = prefix::solve_vlsm(state.level);
    if (!solution.feasible) {
        std::cout << tr("solver failed: ", "求解失败：") << solution.error << "\n";
        return false;
    }
    for (std::size_t i = 0; i < state.chosen.size(); ++i) {
        state.chosen[i] = solution.allocations[i].prefix;
    }
    if (announce) {
        std::cout << tr("solver filled ", "求解器已填充 ") << solution.allocations.size()
                  << tr(" subnets (", " 个子网（") << solution.allocated_addresses
                  << tr(" addresses, ", " 个地址，") << solution.aggregated_routes
                  << tr(" aggregated routes)\n", " 条聚合路由）\n");
    }
    return true;
}

void submit_plan(PlanState& state, const prefix::OperationsOptions& options) {
    const prefix::Level& level = state.level;
    print_report(state);
    const prefix::PlanScore score = prefix::score_plan(level, state.allocations());
    if (!score.valid) {
        std::cout << tr("Plan is not complete or not valid yet.\n", "方案还没完成或还有错误，暂时不能提交。\n");
    } else if (level.operations.enabled) {
        const prefix::OperationsReport report =
            prefix::evaluate_operations(level, state.allocations(), options);
        std::cout << "\n" << prefix::format_operations_report(report);
        if (report.valid_plan && report.stars == 3) {
            std::cout << tr("Perfect plan!\n", "完美方案！\n");
        } else if (report.valid_plan) {
            std::cout << tr("Plan valid. Improve planning or operations for 3 stars.\n",
                            "方案有效。想拿 3 星，可以继续优化规划或运营分数。\n");
        }
    } else if (score.stars == 3) {
        std::cout << tr("Perfect plan!\n", "完美方案！\n");
    } else {
        std::cout << tr("Plan valid. Reduce extra waste or aggregate more routes for 3 stars.\n",
                        "方案有效。想拿 3 星，可以减少额外浪费或让路由更聚合。\n");
    }
}

void print_welcome_banner(const prefix::Level& level) {
    std::cout << tr("== Prefix / 前缀 — VLSM planner ==\n", "== Prefix / 前缀 — VLSM 规划器 ==\n")
              << tr("Goal: split the base address block into subnets with minimal wasted addresses and aggregated routes.\n",
                    "目标：把基地址块切分给各个子网，让地址浪费尽量少、路由尽量能聚合。\n")
              << tr("Columns: Need = required usable hosts | Allocated = your CIDR | Usable = hosts in that CIDR | Addrs = block size | Waste = Addrs - Need.\n",
                    "表格列：需求=至少需要的可用主机数 | 已分配=你分配的 CIDR | 可用=该 CIDR 的可用主机数 | 地址数=整个地址块大小 | 浪费=地址数-需求。\n")
              << tr("Rules: each prefix must be inside the base block, big enough for Need, and not overlap another subnet.\n",
                    "规则：每个前缀必须在基地址块内、容量足够、且不同子网不能重叠。\n");
    if (level.operations.enabled) {
        std::cout << tr("This level also has an operations section: 'submit' runs the traffic simulation and adds an operations score.\n",
                        "这个关卡还有运营部分：'submit' 会接着跑流量模拟并计算运营分。\n");
    }
    std::cout << tr("New here? Type 'guide' for a step-by-step tour, or 'help' for all commands.\n",
                    "第一次玩？输入 guide 进入分步导览，输入 help 查看全部命令。\n")
              << tr("Quick try: 'auto' fills an optimal plan, 'submit' scores it, 'reset' clears, 'quit' exits.\n",
                    "快速尝试：auto 自动填最优方案，submit 评分，reset 清空重来，quit 退出。\n")
              << tr("Type 'language' at any time to toggle English/Chinese; 'language en' or 'language zh' sets it directly.\n\n",
                    "随时输入 language 可切换中英文；输入 language en 或 language zh 可直接指定语言。\n\n");
}

bool wait_for_enter() {
    std::cout << tr("\nPress Enter to continue (or type q + Enter to leave the tour)... ",
                    "\n按回车继续（输入 q 再回车可退出导览）... ")
              << std::flush;
    std::string line;
    if (!std::getline(std::cin, line)) {
        return false;
    }
    std::istringstream input(line);
    std::string word;
    input >> word;
    return !(word == "q" || word == "quit");
}

void guided_tour(PlanState& state, const prefix::OperationsOptions& options) {
    const prefix::Level& level = state.level;
    std::cout << "\n" << tr("================ GUIDED TOUR ================\n",
                            "================ 分步导览 ================\n")
              << tr("Step 1/5 — What am I looking at?\n", "第 1/5 步 — 我在看什么？\n")
              << tr("The table above is the level: base block ", "上面的表格就是关卡：基地址块 ")
              << prefix::format_prefix(level.base_block) << tr(" and ", "，共 ") << level.requests.size()
              << tr(" subnets, each with a required usable host count (Need).\n",
                    " 个子网，每个子网都有一个最低可用主机数需求（需求列）。\n")
              << tr("Your job: assign every subnet a CIDR prefix inside the base block.\n",
                    "你的任务：在基地址块内，给每个子网分配一个 CIDR 前缀。\n")
              << tr("Usable hosts: /24 = 254, /25 = 126, /26 = 62, /27 = 30, /28 = 14, /31 = 2 (RFC 3021), /32 = 1.\n",
                    "可用主机数：/24=254，/25=126，/26=62，/27=30，/28=14，/31=2（RFC 3021 点对点），/32=1。\n")
              << tr("Scoring: 70% for using as few addresses as possible (extra waste = allocated - optimal),\n",
                    "评分：70% 看地址分配是否省（额外浪费 = 你的分配 - 最优分配），\n")
              << tr("30% for route aggregation (two sibling prefixes, e.g. two /25s, merge into one /24 route).\n",
                    "30% 看路由聚合（两个兄弟前缀，比如两个 /25，可以合并成一条 /24 路由）。\n");
    if (level.operations.enabled) {
        std::cout << tr("This level also simulates traffic after a valid plan: ops score = 100 * delivery rate * min(1, target p95 / p95).\n",
                        "这个关卡在方案有效后还会模拟流量：运营分 = 100 × 送达率 × min(1, 目标 p95 / 实际 p95)。\n");
    }
    if (!wait_for_enter()) {
        return;
    }

    std::cout << "\n" << tr("Step 2/5 — Let the solver show one optimal allocation.\n",
                            "第 2/5 步 — 先让求解器展示一个最优分配。\n")
              << tr("The solver sorts blocks largest first and packs them from the start of the base block,\n",
                    "求解器把地址块从大到小排序，并从基地址块开头依次紧凑放置，\n")
              << tr("so every subnet gets the smallest block that fits and stays aligned.\n",
                    "这样每个子网都拿到能装下的最小块，而且自然对齐。\n");
    if (!auto_fill(state, false)) {
        return;
    }
    print_table(state);
    if (!wait_for_enter()) {
        return;
    }

    std::cout << "\n" << tr("Step 3/5 — Look at the prefix tree.\n", "第 3/5 步 — 看看前缀树。\n")
              << tr("Each line is a prefix node. [aggregated route] marks a block fully covered by its children\n",
                    "每一行是一个前缀节点。标着 [聚合路由] 的块表示它的子节点已经完整覆盖了它，\n")
              << tr("that can be advertised as one route.\n", "可以合并成一条路由发布。\n\n")
              << prefix::format_plan_tree(level, state.allocations());
    if (!wait_for_enter()) {
        return;
    }

    std::cout << "\n" << tr("Step 4/5 — Submit the plan for scoring.\n", "第 4/5 步 — 提交方案打分。\n")
              << tr("submit validates completeness, capacity, overlap and base-block containment, then prints the plan score",
                    "submit 会检查是否完整、容量是否够、是否重叠、是否越界，然后打印规划分");
    if (level.operations.enabled) {
        std::cout << tr(" and runs the operations simulation", "，并运行运营流量模拟");
    }
    std::cout << tr(".\n", "。\n");
    if (!wait_for_enter()) {
        return;
    }
    submit_plan(state, options);

    const std::string first_name = level.requests.empty() ? std::string("hq") : level.requests.front().name;
    const std::string first_prefix =
        (!state.chosen.empty() && state.chosen.front().has_value())
            ? prefix::format_prefix(*state.chosen.front())
            : std::string("<cidr>");
    std::cout << "\n" << tr("Step 5/5 — Your turn!\n", "第 5/5 步 — 轮到你了！\n")
              << tr("The plan stays on the board so you can inspect it. Try:\n",
                    "方案会留在面板上供你查看。接下来可以试：\n")
              << tr("  reset                       clear everything and plan by hand\n",
                    "  reset                       清空所有分配，自己从头规划\n")
              << "  alloc " << first_name << " " << first_prefix << tr("   allocate a prefix to a subnet\n",
                                                                      "   给子网分配一个前缀\n")
              << "  unalloc " << first_name << tr("                  remove one allocation\n", "                  删除该分配\n")
              << tr("  tree / list / submit        inspect / check / score\n",
                    "  tree / list / submit        看树 / 看表 / 提交评分\n")
              << tr("  auto                        refill the optimal plan\n", "  auto                        重新填入最优方案\n")
              << tr("  quit                        exit\n", "  quit                        退出\n")
              << tr("Tour finished — back to the normal prompt.\n", "导览结束，回到正常提示符。\n");
}

void print_usage(const char* program) {
    std::cout << tr("Usage: ", "用法：") << program << tr(" [level-file] [options]\n", " [关卡文件] [选项]\n")
              << "\n"
              << tr("Options:\n", "选项：\n")
              << tr("  --lang <en|zh>   output language (default: system UI language; env PREFIX_LANG)\n",
                    "  --lang <en|zh>   输出语言（默认跟随系统界面语言；也可用环境变量 PREFIX_LANG）\n")
              << tr("  --auto           solve the level, print the report and exit\n",
                    "  --auto           自动求解、打印报告并退出\n")
              << tr("  --packets <N>    operations simulation packet count (overrides level default)\n",
                    "  --packets <N>    运营模拟发包数（覆盖关卡默认值）\n")
              << tr("  --seed <N>       operations simulation RNG seed (overrides level default)\n",
                    "  --seed <N>       运营模拟随机种子（覆盖关卡默认值）\n")
              << tr("  --rate <pps>     override Poisson arrival rate for operations\n",
                    "  --rate <pps>     覆盖运营模拟的泊松到达率\n")
              << tr("  --help           show this help\n", "  --help           显示本帮助\n")
              << "\n"
              << tr("Without a level file the built-in vlsm-101 planning level is used.\n",
                    "不指定关卡文件时使用内置的 vlsm-101 规划关卡。\n")
              << tr("Use levels\\branch-office.net for a level with planning + operations.\n",
                    "想看“规划 + 运营模拟”完整关卡，请传入 levels\\branch-office.net。\n");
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

    bool auto_mode = false;
    std::optional<std::string> level_path;
    prefix::OperationsOptions operations_options;

    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& arg = args[i];
        if (arg == "--help" || arg == "-h") {
            print_usage(argv[0]);
            return 0;
        }
        if (arg == "--auto") {
            auto_mode = true;
        } else if (arg == "--packets") {
            std::uint64_t value = 0;
            if (i + 1 >= args.size() || !parse_u64(args[++i], value) || value == 0) {
                std::cerr << tr("error: --packets requires a positive integer\n",
                                "错误：--packets 需要一个正整数\n");
                return 2;
            }
            operations_options.packets = value;
        } else if (arg == "--seed") {
            std::uint64_t value = 0;
            if (i + 1 >= args.size() || !parse_u64(args[++i], value)) {
                std::cerr << tr("error: --seed requires a non-negative integer\n",
                                "错误：--seed 需要一个非负整数\n");
                return 2;
            }
            operations_options.seed = value;
        } else if (arg == "--rate") {
            double value = 0.0;
            if (i + 1 >= args.size() || !parse_positive_double(args[++i], value)) {
                std::cerr << tr("error: --rate requires a positive number\n",
                                "错误：--rate 需要一个正数\n");
                return 2;
            }
            operations_options.rate_override_pps = value;
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << tr("error: unknown option ", "错误：未知选项 ") << arg << "\n";
            print_usage(argv[0]);
            return 2;
        } else if (!level_path.has_value()) {
            level_path = arg;
        } else {
            std::cerr << tr("error: multiple level files given\n", "错误：一次只能指定一个关卡文件\n");
            return 2;
        }
    }

    prefix::Level level;
    try {
        level = level_path.has_value() ? prefix::load_level_file(*level_path)
                                       : prefix::parse_level(prefix::default_level_text());
    } catch (const std::exception& e) {
        std::cerr << tr("error: ", "错误：") << e.what() << "\n";
        return 1;
    }

    PlanState state(level);

    if (auto_mode) {
        if (!auto_fill(state, false)) {
            return 1;
        }
        print_report(state);
        if (level.operations.enabled) {
            print_operations(state, operations_options);
        }
        return 0;
    }

    print_welcome_banner(level);
    print_table(state);

    std::string line;
    for (;;) {
        std::cout << "\nprefix> " << std::flush;
        if (!std::getline(std::cin, line)) {
            break;
        }
        std::istringstream input(line);
        std::string command;
        input >> command;
        if (command.empty()) {
            continue;
        }

        if (command == "guide" || command == "tutorial" || command == "tour") {
            guided_tour(state, operations_options);
        } else if (command == "language" || command == "lang") {
            std::string language_value;
            input >> language_value;
            switch_language_interactive(language_value);
        } else if (command == "help") {
            print_help();
        } else if (command == "list" || command == "show") {
            print_table(state);
        } else if (command == "tree") {
            std::cout << prefix::format_plan_tree(level, state.allocations());
        } else if (command == "submit" || command == "check") {
            submit_plan(state, operations_options);
        } else if (command == "run") {
            if (!level.operations.enabled) {
                std::cout << tr("this level has no operations config\n", "这个关卡没有运营配置\n");
            } else {
                print_table(state);
                print_operations(state, operations_options);
            }
        } else if (command == "auto") {
            if (auto_fill(state, true)) {
                print_report(state);
                if (level.operations.enabled) {
                    print_operations(state, operations_options);
                }
            }
        } else if (command == "alloc") {
            std::string name;
            std::string prefix_text;
            std::string extra;
            if (!(input >> name >> prefix_text) || (input >> extra)) {
                std::cout << tr("usage: alloc <subnet> <cidr>\n", "用法：alloc <子网> <cidr>\n");
                continue;
            }
            const int index = find_request(level, name);
            if (index < 0) {
                std::cout << tr("unknown subnet: ", "未知子网：") << name << "\n";
                continue;
            }
            const std::optional<prefix::IpPrefix> parsed = prefix::parse_prefix(prefix_text);
            if (!parsed.has_value()) {
                std::cout << tr("invalid prefix: ", "无效前缀：") << prefix_text << "\n";
                continue;
            }
            const prefix::SubnetRequest& request = level.requests[static_cast<std::size_t>(index)];
            if (!prefix::prefix_contains(level.base_block, *parsed)) {
                std::cout << tr("error: ", "错误：") << prefix::format_prefix(*parsed)
                          << tr(" is outside base block ", " 不在基地址块内：")
                          << prefix::format_prefix(level.base_block) << "\n";
                continue;
            }
            const std::uint64_t usable = prefix::usable_hosts(*parsed);
            if (usable < request.required_hosts) {
                std::cout << tr("error: ", "错误：") << prefix::format_prefix(*parsed) << tr(" has ", " 只有 ")
                          << usable << tr(" usable hosts, but ", " 个可用主机，但 ") << name
                          << tr(" needs ", " 需要 ") << request.required_hosts << "\n";
                continue;
            }
            bool conflict = false;
            for (std::size_t j = 0; j < state.chosen.size(); ++j) {
                if (static_cast<int>(j) == index || !state.chosen[j].has_value()) {
                    continue;
                }
                const prefix::IpPrefix& other = *state.chosen[j];
                if (prefix::prefix_contains(*parsed, other) || prefix::prefix_contains(other, *parsed)) {
                    std::cout << tr("error: ", "错误：") << prefix::format_prefix(*parsed)
                              << tr(" overlaps ", " 与 ") << level.requests[j].name << " "
                              << prefix::format_prefix(other) << "\n";
                    conflict = true;
                    break;
                }
            }
            if (conflict) {
                continue;
            }
            state.chosen[static_cast<std::size_t>(index)] = *parsed;
            std::cout << tr("allocated ", "已分配 ") << name << " -> " << prefix::format_prefix(*parsed)
                      << " (" << usable << tr(" usable hosts, needs ", " 个可用主机，需要 ") << request.required_hosts
                      << ")\n";
        } else if (command == "unalloc") {
            std::string name;
            std::string extra;
            if (!(input >> name) || (input >> extra)) {
                std::cout << tr("usage: unalloc <subnet>\n", "用法：unalloc <子网>\n");
                continue;
            }
            const int index = find_request(level, name);
            if (index < 0) {
                std::cout << tr("unknown subnet: ", "未知子网：") << name << "\n";
                continue;
            }
            if (!state.chosen[static_cast<std::size_t>(index)].has_value()) {
                std::cout << tr("subnet ", "子网 ") << name << tr(" is not allocated\n", " 还没有分配\n");
                continue;
            }
            state.chosen[static_cast<std::size_t>(index)].reset();
            std::cout << tr("unallocated ", "已取消分配 ") << name << "\n";
        } else if (command == "reset") {
            for (auto& slot : state.chosen) {
                slot.reset();
            }
            std::cout << tr("all allocations cleared\n", "已清空所有分配\n");
        } else if (command == "quit" || command == "exit") {
            break;
        } else {
            std::cout << tr("unknown command: ", "未知命令：") << command
                      << tr(" (type 'help' for commands)\n", "（输入 help 查看命令）\n");
        }
    }

    return 0;
}
