#include "prefix/vlsm.hpp"

#include "prefix/i18n.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iomanip>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace prefix {

std::uint64_t usable_hosts(std::uint8_t length) {
    if (length > 32) {
        throw std::invalid_argument("prefix length must be in [0, 32]");
    }
    if (length == 32) {
        return 1;
    }
    if (length == 31) {
        return 2; // RFC 3021 point-to-point link
    }
    return (std::uint64_t{1} << (32 - static_cast<int>(length))) - 2;
}

std::uint64_t usable_hosts(const IpPrefix& prefix) {
    return usable_hosts(prefix.length);
}

std::optional<std::uint8_t> required_prefix_length(std::uint64_t hosts) {
    if (hosts == 0) {
        return std::nullopt;
    }
    for (int length = 32; length >= 0; --length) {
        if (usable_hosts(static_cast<std::uint8_t>(length)) >= hosts) {
            return static_cast<std::uint8_t>(length);
        }
    }
    return std::nullopt;
}

std::size_t count_aggregated_routes(std::vector<IpPrefix> prefixes) {
    if (prefixes.empty()) {
        return 0;
    }
    std::set<std::pair<Ipv4, int>> blocks;
    for (const IpPrefix& prefix : prefixes) {
        if (prefix.length > 32) {
            throw std::invalid_argument("prefix length must be in [0, 32]");
        }
        blocks.insert({prefix.network & mask_for_length(prefix.length), static_cast<int>(prefix.length)});
    }

    bool merged = true;
    while (merged) {
        merged = false;
        for (auto it = blocks.begin(); it != blocks.end(); ++it) {
            const Ipv4 network = it->first;
            const int length = it->second;
            if (length == 0) {
                continue;
            }
            const Ipv4 sibling_network = network ^ (Ipv4{1} << (32 - length));
            const auto sibling = blocks.find({sibling_network, length});
            if (sibling == blocks.end()) {
                continue;
            }
            const int parent_length = length - 1;
            const Ipv4 parent_network = network & mask_for_length(static_cast<std::uint8_t>(parent_length));
            blocks.erase(it);
            blocks.erase(sibling);
            blocks.insert({parent_network, parent_length});
            merged = true;
            break;
        }
    }
    return blocks.size();
}

VlsmSolution solve_vlsm(const Level& level) {
    VlsmSolution solution;
    if (level.requests.empty()) {
        solution.error = tr("level has no subnet requests", "关卡没有子网需求");
        return solution;
    }

    struct Item {
        std::size_t index = 0;
        std::uint8_t length = 0;
        std::uint64_t block_size = 0;
    };

    std::vector<Item> order;
    order.reserve(level.requests.size());
    for (std::size_t i = 0; i < level.requests.size(); ++i) {
        const SubnetRequest& request = level.requests[i];
        const std::optional<std::uint8_t> length = required_prefix_length(request.required_hosts);
        if (!length.has_value()) {
            solution.error = std::string(tr("subnet ", "子网 ")) + request.name +
                             tr(" cannot fit in IPv4", " 无法在 IPv4 中装下");
            return solution;
        }
        if (*length < level.base_block.length) {
            solution.error = std::string(tr("subnet ", "子网 ")) + request.name +
                             tr(" needs a larger block than the base block ", " 需要的地址块比基地址块更大：") +
                             format_prefix(level.base_block);
            return solution;
        }
        const std::uint64_t block_size = std::uint64_t{1} << (32 - static_cast<int>(*length));
        order.push_back(Item{i, *length, block_size});
    }

    // Largest blocks first (smallest prefix length first); index breaks ties.
    std::sort(order.begin(), order.end(), [](const Item& a, const Item& b) {
        if (a.length != b.length) {
            return a.length < b.length;
        }
        return a.index < b.index;
    });

    const std::uint64_t base_start = level.base_block.network;
    const std::uint64_t base_end = base_start + prefix_size(level.base_block);
    std::uint64_t cursor = base_start;

    solution.allocations.resize(level.requests.size());
    for (const Item& item : order) {
        const std::uint64_t size = item.block_size;
        const std::uint64_t aligned = ((cursor + size - 1) / size) * size;
        if (aligned + size > base_end) {
            solution.allocations.clear();
            solution.allocated_addresses = 0;
            solution.error = std::string(tr("not enough address space in base block ", "基地址块地址空间不足：")) +
                             format_prefix(level.base_block);
            return solution;
        }
        cursor = aligned + size;

        const SubnetRequest& request = level.requests[item.index];
        const IpPrefix prefix = make_prefix(static_cast<Ipv4>(aligned), item.length);
        SubnetAllocation allocation;
        allocation.subnet = request.name;
        allocation.prefix = prefix;
        allocation.required_hosts = request.required_hosts;
        allocation.usable = usable_hosts(prefix);
        allocation.address_count = size;
        allocation.wasted_addresses = size - request.required_hosts;
        solution.allocations[item.index] = allocation;
        solution.allocated_addresses += size;
    }

    std::vector<IpPrefix> prefixes;
    prefixes.reserve(solution.allocations.size());
    for (const SubnetAllocation& allocation : solution.allocations) {
        prefixes.push_back(allocation.prefix);
    }
    solution.aggregated_routes = count_aggregated_routes(prefixes);
    solution.feasible = true;
    return solution;
}

PlanValidation validate_plan(const Level& level, const std::vector<Allocation>& allocations) {
    PlanValidation result;
    std::vector<int> seen(level.requests.size(), 0);
    std::vector<Allocation> present;

    const auto find_request = [&level](const std::string& name) -> int {
        for (std::size_t i = 0; i < level.requests.size(); ++i) {
            if (level.requests[i].name == name) {
                return static_cast<int>(i);
            }
        }
        return -1;
    };

    for (const Allocation& allocation : allocations) {
        const int index = find_request(allocation.subnet);
        if (index < 0) {
            result.errors.push_back(std::string(tr("unknown subnet: ", "未知子网：")) + allocation.subnet);
            continue;
        }
        const auto slot = static_cast<std::size_t>(index);
        if (seen[slot] > 0) {
            result.errors.push_back(std::string(tr("duplicate allocation for subnet: ", "子网重复分配：")) +
                                    allocation.subnet);
            continue;
        }
        seen[slot] = 1;
        present.push_back(allocation);
    }

    result.complete = true;
    for (std::size_t i = 0; i < level.requests.size(); ++i) {
        if (seen[i] == 0) {
            result.complete = false;
            result.errors.push_back(std::string(tr("missing subnet: ", "缺少子网：")) + level.requests[i].name);
        }
    }

    for (const Allocation& allocation : present) {
        const int index = find_request(allocation.subnet);
        const SubnetRequest& request = level.requests[static_cast<std::size_t>(index)];
        SubnetAllocation info;
        info.subnet = allocation.subnet;
        info.prefix = allocation.prefix;
        info.required_hosts = request.required_hosts;

        if (allocation.prefix.length > 32) {
            result.errors.push_back(std::string(tr("invalid prefix length for subnet: ", "前缀长度非法：")) +
                                    allocation.subnet);
            result.allocations.push_back(info);
            continue;
        }

        info.usable = usable_hosts(allocation.prefix);
        info.address_count = prefix_size(allocation.prefix);
        info.wasted_addresses = info.address_count >= request.required_hosts
                                    ? info.address_count - request.required_hosts
                                    : 0;

        if (!prefix_contains(level.base_block, allocation.prefix)) {
            result.errors.push_back(std::string(tr("subnet ", "子网 ")) + allocation.subnet +
                                    tr(" prefix ", " 的前缀 ") + format_prefix(allocation.prefix) +
                                    tr(" is outside base block ", " 不在基地址块内：") +
                                    format_prefix(level.base_block));
        }
        if (info.usable < request.required_hosts) {
            result.errors.push_back(std::string(tr("subnet ", "子网 ")) + allocation.subnet +
                                    tr(" needs ", " 需要 ") + std::to_string(request.required_hosts) +
                                    tr(" usable hosts but ", " 个可用主机，但 ") +
                                    format_prefix(allocation.prefix) + tr(" only has ", " 只有 ") +
                                    std::to_string(info.usable));
        }
        result.allocations.push_back(info);
    }

    for (std::size_t i = 0; i < present.size(); ++i) {
        for (std::size_t j = i + 1; j < present.size(); ++j) {
            const IpPrefix& a = present[i].prefix;
            const IpPrefix& b = present[j].prefix;
            if (a.length > 32 || b.length > 32) {
                continue;
            }
            if (prefix_contains(a, b) || prefix_contains(b, a)) {
                result.errors.push_back(std::string(tr("overlap: ", "重叠：")) + present[i].subnet + " " +
                                        format_prefix(a) + tr(" overlaps ", " 与 ") + present[j].subnet +
                                        " " + format_prefix(b) + tr("", " 重叠"));
            }
        }
    }

    result.valid = result.complete && result.errors.empty();
    return result;
}

PlanScore score_plan(const Level& level, const std::vector<Allocation>& allocations) {
    PlanScore score;
    for (const SubnetRequest& request : level.requests) {
        score.required_total += request.required_hosts;
    }

    const PlanValidation validation = validate_plan(level, allocations);
    score.errors = validation.errors;
    score.valid = validation.valid;
    if (!validation.valid) {
        return score;
    }

    const VlsmSolution optimal = solve_vlsm(level);
    if (!optimal.feasible) {
        score.valid = false;
        score.errors.push_back(std::string(tr("level has no feasible optimal solution: ", "关卡没有可行最优解：")) +
                               optimal.error);
        return score;
    }

    score.optimal_allocated = optimal.allocated_addresses;
    score.optimal_routes = optimal.aggregated_routes;

    std::uint64_t allocated = 0;
    std::vector<IpPrefix> prefixes;
    for (const SubnetAllocation& allocation : validation.allocations) {
        allocated += allocation.address_count;
        prefixes.push_back(allocation.prefix);
    }
    score.allocated_total = allocated;
    score.extra_waste = allocated > optimal.allocated_addresses ? allocated - optimal.allocated_addresses : 0;
    score.waste_rate = allocated > 0
                           ? static_cast<double>(allocated - score.required_total) / static_cast<double>(allocated)
                           : 0.0;
    score.aggregated_routes = count_aggregated_routes(prefixes);

    const double allocation_part =
        allocated > 0
            ? std::min(1.0, static_cast<double>(optimal.allocated_addresses) / static_cast<double>(allocated))
            : 1.0;
    const double route_part =
        score.aggregated_routes > 0
            ? std::min(1.0, static_cast<double>(optimal.aggregated_routes) /
                                static_cast<double>(score.aggregated_routes))
            : 0.0;
    score.score = static_cast<int>(std::lround(70.0 * allocation_part + 30.0 * route_part));
    score.score = std::clamp(score.score, 0, 100);

    if (score.extra_waste == 0 && score.aggregated_routes <= score.optimal_routes) {
        score.stars = 3;
    } else if (score.extra_waste <= optimal.allocated_addresses / 4) {
        score.stars = 2;
    } else {
        score.stars = 1;
    }
    return score;
}

std::string format_score(const PlanScore& score) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(1);
    if (!score.valid) {
        out << tr("Valid      : no\n", "有效       : 否\n");
        for (const std::string& error : score.errors) {
            out << "  - " << error << "\n";
        }
        return out.str();
    }
    out << tr("Valid      : yes\n", "有效       : 是\n");
    out << tr("Required   : ", "需求主机   : ") << score.required_total << tr(" hosts\n", " 台\n");
    out << tr("Allocated  : ", "已分配     : ") << score.allocated_total << tr(" addresses (optimal ", " 个地址（最优 ")
        << score.optimal_allocated << tr(")\n", " 个）\n");
    out << tr("Extra waste: ", "额外浪费   : ") << score.extra_waste << tr(" addresses; total waste rate ", " 个地址；总浪费率 ")
        << (score.waste_rate * 100.0) << "%\n";
    out << tr("Routes     : ", "聚合路由   : ") << score.aggregated_routes << tr(" after aggregation (optimal ", " 条（最优 ")
        << score.optimal_routes << tr(")\n", " 条）\n");
    out << tr("Score      : ", "得分       : ") << score.score << "/100  ";
    for (int i = 0; i < 3; ++i) {
        out << (i < score.stars ? "*" : "-");
    }
    out << tr(" (", "（") << score.stars << tr("/3 stars)\n", "/3 星）\n");
    return out.str();
}

std::string format_plan_tree(const Level& level, const std::vector<Allocation>& allocations) {
    struct Node {
        int child[2] = {-1, -1};
        int alloc = -1;
    };

    std::vector<Node> nodes(1);
    std::vector<Allocation> entries;

    for (const Allocation& allocation : allocations) {
        if (allocation.prefix.length > 32 || allocation.prefix.length < level.base_block.length) {
            continue;
        }
        if (!prefix_contains(level.base_block, allocation.prefix)) {
            continue;
        }
        int current = 0;
        for (int i = static_cast<int>(level.base_block.length);
             i < static_cast<int>(allocation.prefix.length); ++i) {
            const int bit = static_cast<int>((allocation.prefix.network >> (31 - i)) & 1u);
            if (nodes[static_cast<std::size_t>(current)].child[bit] < 0) {
                nodes[static_cast<std::size_t>(current)].child[bit] = static_cast<int>(nodes.size());
                nodes.push_back(Node{});
            }
            current = nodes[static_cast<std::size_t>(current)].child[bit];
        }
        if (nodes[static_cast<std::size_t>(current)].alloc < 0) {
            nodes[static_cast<std::size_t>(current)].alloc = static_cast<int>(entries.size());
        }
        entries.push_back(allocation);
    }

    std::vector<bool> covered(nodes.size(), false);
    std::function<bool(int)> compute_covered = [&](int index) -> bool {
        const Node& node = nodes[static_cast<std::size_t>(index)];
        if (node.alloc >= 0) {
            covered[static_cast<std::size_t>(index)] = true;
            return true;
        }
        const int left = node.child[0];
        const int right = node.child[1];
        if (left < 0 || right < 0) {
            covered[static_cast<std::size_t>(index)] = false;
            return false;
        }
        const bool left_full = compute_covered(left);
        const bool right_full = compute_covered(right);
        covered[static_cast<std::size_t>(index)] = left_full && right_full;
        return covered[static_cast<std::size_t>(index)];
    };
    compute_covered(0);

    const auto child_count = [&nodes](int index) {
        const Node& node = nodes[static_cast<std::size_t>(index)];
        int count = 0;
        if (node.child[0] >= 0) {
            ++count;
        }
        if (node.child[1] >= 0) {
            ++count;
        }
        return count;
    };

    std::ostringstream out;
    out << format_prefix(level.base_block);
    if (nodes[0].alloc >= 0) {
        out << "  " << entries[static_cast<std::size_t>(nodes[0].alloc)].subnet;
    } else if (covered[0]) {
        out << "  " << tr("[aggregated route]", "[聚合路由]");
    }
    out << "\n";

    std::function<void(int, IpPrefix, const std::string&, bool, bool)> render =
        [&](int node_index, IpPrefix current, const std::string& indent, bool is_last, bool parent_covered) {
            while (nodes[static_cast<std::size_t>(node_index)].alloc < 0 && child_count(node_index) == 1) {
                const int bit = nodes[static_cast<std::size_t>(node_index)].child[0] >= 0 ? 0 : 1;
                current = IpPrefix{current.network | (static_cast<Ipv4>(bit) << (31 - current.length)),
                                   static_cast<std::uint8_t>(current.length + 1)};
                node_index = nodes[static_cast<std::size_t>(node_index)].child[bit];
            }

            out << indent << (is_last ? "`-- " : "|-- ") << format_prefix(current);
            if (nodes[static_cast<std::size_t>(node_index)].alloc >= 0) {
                out << "  " << entries[static_cast<std::size_t>(nodes[static_cast<std::size_t>(node_index)].alloc)].subnet;
            } else if (!parent_covered && covered[static_cast<std::size_t>(node_index)]) {
                out << "  " << tr("[aggregated route]", "[聚合路由]");
            }
            out << "\n";

            const std::string child_indent = indent + (is_last ? "    " : "|   ");
            std::vector<int> child_bits;
            for (int bit = 0; bit < 2; ++bit) {
                if (nodes[static_cast<std::size_t>(node_index)].child[bit] >= 0) {
                    child_bits.push_back(bit);
                }
            }
            for (std::size_t i = 0; i < child_bits.size(); ++i) {
                const int bit = child_bits[i];
                const IpPrefix next{
                    current.network | (static_cast<Ipv4>(bit) << (31 - current.length)),
                    static_cast<std::uint8_t>(current.length + 1)};
                render(nodes[static_cast<std::size_t>(node_index)].child[bit], next, child_indent,
                       i + 1 == child_bits.size(), covered[static_cast<std::size_t>(node_index)]);
            }
        };

    std::vector<int> root_bits;
    for (int bit = 0; bit < 2; ++bit) {
        if (nodes[0].child[bit] >= 0) {
            root_bits.push_back(bit);
        }
    }
    if (root_bits.empty()) {
        out << tr("  (no allocations yet)\n", "  （尚未分配）\n");
    } else {
        for (std::size_t i = 0; i < root_bits.size(); ++i) {
            const int bit = root_bits[i];
            const IpPrefix next{
                level.base_block.network | (static_cast<Ipv4>(bit) << (31 - level.base_block.length)),
                static_cast<std::uint8_t>(level.base_block.length + 1)};
            render(nodes[0].child[bit], next, "", i + 1 == root_bits.size(), covered[0] || nodes[0].alloc >= 0);
        }
    }
    return out.str();
}

} // namespace prefix
