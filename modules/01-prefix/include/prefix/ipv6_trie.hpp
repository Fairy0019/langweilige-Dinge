#pragma once

#include "prefix/ipv6.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <vector>

namespace prefix {

// Binary prefix trie for 128-bit IPv6 prefixes. Each level consumes one bit,
// MSB first; longest_match walks at most 128 levels.
template <class T>
class Ipv6Trie {
public:
    void insert(const Ipv6Prefix& prefix, const T& value) {
        require_valid(prefix);
        int cur = 0;
        for (int i = 0; i < static_cast<int>(prefix.length); ++i) {
            const int bit = bit_at(prefix.network, i);
            int next = nodes_[static_cast<std::size_t>(cur)].child[bit];
            if (next < 0) {
                next = static_cast<int>(nodes_.size());
                nodes_.push_back(Node{});
                nodes_[static_cast<std::size_t>(cur)].child[bit] = next;
            }
            cur = next;
        }
        Node& node = nodes_[static_cast<std::size_t>(cur)];
        if (!node.value.has_value()) {
            ++entries_;
        }
        node.value = value;
    }

    bool erase(const Ipv6Prefix& prefix) {
        require_valid(prefix);
        int cur = 0;
        for (int i = 0; i < static_cast<int>(prefix.length); ++i) {
            const int bit = bit_at(prefix.network, i);
            const int next = nodes_[static_cast<std::size_t>(cur)].child[bit];
            if (next < 0) {
                return false;
            }
            cur = next;
        }
        Node& node = nodes_[static_cast<std::size_t>(cur)];
        if (!node.value.has_value()) {
            return false;
        }
        node.value.reset();
        --entries_;
        return true;
    }

    [[nodiscard]] std::optional<T> longest_match(const Ipv6& ip) const {
        int cur = 0;
        std::optional<T> best = nodes_[0].value;
        for (int i = 0; i < 128; ++i) {
            const int bit = bit_at(ip, i);
            const int next = nodes_[static_cast<std::size_t>(cur)].child[bit];
            if (next < 0) {
                break;
            }
            cur = next;
            const Node& node = nodes_[static_cast<std::size_t>(cur)];
            if (node.value.has_value()) {
                best = node.value;
            }
        }
        return best;
    }

    [[nodiscard]] std::optional<T> exact_match(const Ipv6Prefix& prefix) const {
        require_valid(prefix);
        int cur = 0;
        for (int i = 0; i < static_cast<int>(prefix.length); ++i) {
            const int bit = bit_at(prefix.network, i);
            const int next = nodes_[static_cast<std::size_t>(cur)].child[bit];
            if (next < 0) {
                return std::nullopt;
            }
            cur = next;
        }
        return nodes_[static_cast<std::size_t>(cur)].value;
    }

    [[nodiscard]] std::size_t size() const noexcept { return entries_; }
    [[nodiscard]] bool empty() const noexcept { return entries_ == 0; }
    [[nodiscard]] std::size_t node_count() const noexcept { return nodes_.size(); }

    void clear() {
        nodes_.assign(1, Node{});
        entries_ = 0;
    }

private:
    struct Node {
        int child[2] = {-1, -1};
        std::optional<T> value;
    };

    static int bit_at(const Ipv6& ip, int index) {
        const auto hextet = static_cast<std::size_t>(index / 16);
        return static_cast<int>((ip.hextets[hextet] >> (15 - (index % 16))) & 1u);
    }

    static void require_valid(const Ipv6Prefix& prefix) {
        if (prefix.length > 128) {
            throw std::invalid_argument("IPv6 prefix length must be in [0, 128]");
        }
    }

    std::vector<Node> nodes_{Node{}};
    std::size_t entries_ = 0;
};

} // namespace prefix
