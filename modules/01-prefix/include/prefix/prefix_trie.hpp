#pragma once

#include "prefix/ip.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <vector>

namespace prefix {

// Binary prefix trie (the data structure behind a routing table).
// Each level consumes one bit of the IPv4 address, MSB first.
// erase() clears the value but does not reclaim nodes; clear() resets the pool.
template <class T>
class PrefixTrie {
public:
    void insert(const IpPrefix& prefix, const T& value) {
        require_valid(prefix);
        int cur = 0;
        for (std::uint8_t i = 0; i < prefix.length; ++i) {
            const int bit = static_cast<int>((prefix.network >> (31 - i)) & 1u);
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

    bool erase(const IpPrefix& prefix) {
        require_valid(prefix);
        int cur = 0;
        for (std::uint8_t i = 0; i < prefix.length; ++i) {
            const int bit = static_cast<int>((prefix.network >> (31 - i)) & 1u);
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

    // Longest prefix match: walk down as far as possible, remembering the
    // deepest node that carries a value.
    [[nodiscard]] std::optional<T> longest_match(Ipv4 ip) const {
        int cur = 0;
        std::optional<T> best = nodes_[0].value;
        for (std::uint8_t i = 0; i < 32; ++i) {
            const int bit = static_cast<int>((ip >> (31 - i)) & 1u);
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

    [[nodiscard]] std::optional<T> exact_match(const IpPrefix& prefix) const {
        require_valid(prefix);
        int cur = 0;
        for (std::uint8_t i = 0; i < prefix.length; ++i) {
            const int bit = static_cast<int>((prefix.network >> (31 - i)) & 1u);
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
    static void require_valid(const IpPrefix& prefix) {
        if (prefix.length > 32) {
            throw std::invalid_argument("prefix length must be in [0, 32]");
        }
    }

    struct Node {
        int child[2] = {-1, -1};
        std::optional<T> value;
    };

    std::vector<Node> nodes_{Node{}};
    std::size_t entries_ = 0;
};

} // namespace prefix
