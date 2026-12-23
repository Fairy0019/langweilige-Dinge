#pragma once

#include "prefix/ip.hpp"
#include "prefix/prefix_trie.hpp"

#include <cstddef>
#include <optional>

namespace prefix {

struct Route {
    int next_hop = -1;

    friend bool operator==(const Route&, const Route&) = default;
};

// A router's routing table: prefix -> next-hop node, backed by a prefix trie.
class RoutingTable {
public:
    void add_route(const IpPrefix& prefix, int next_hop) {
        trie_.insert(prefix, Route{next_hop});
    }

    [[nodiscard]] std::optional<int> lookup(Ipv4 destination) const {
        const std::optional<Route> route = trie_.longest_match(destination);
        if (!route.has_value()) {
            return std::nullopt;
        }
        return route->next_hop;
    }

    [[nodiscard]] std::size_t size() const noexcept { return trie_.size(); }
    [[nodiscard]] const PrefixTrie<Route>& trie() const noexcept { return trie_; }

private:
    PrefixTrie<Route> trie_;
};

} // namespace prefix
