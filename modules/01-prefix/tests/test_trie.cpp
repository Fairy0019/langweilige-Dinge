#include "test_framework.hpp"

#include "prefix/prefix_trie.hpp"

#include <cstdint>
#include <optional>
#include <random>
#include <set>
#include <utility>
#include <vector>

using namespace prefix;

namespace {

IpPrefix pfx(const char* text) {
    const std::optional<IpPrefix> parsed = parse_prefix(text);
    CHECK(parsed.has_value());
    return *parsed;
}

Ipv4 addr(const char* text) {
    const std::optional<Ipv4> parsed = parse_ipv4(text);
    CHECK(parsed.has_value());
    return *parsed;
}

} // namespace

TEST_CASE(trie_longest_prefix_match) {
    PrefixTrie<int> trie;
    CHECK(trie.empty());
    CHECK(!trie.longest_match(addr("10.0.0.1")).has_value());

    trie.insert(pfx("0.0.0.0/0"), 1);
    trie.insert(pfx("10.0.0.0/8"), 2);
    trie.insert(pfx("10.1.0.0/16"), 3);
    trie.insert(pfx("10.1.2.3/32"), 4);

    CHECK_EQ(*trie.longest_match(addr("8.8.8.8")), 1);
    CHECK_EQ(*trie.longest_match(addr("10.2.3.4")), 2);
    CHECK_EQ(*trie.longest_match(addr("10.1.9.9")), 3);
    CHECK_EQ(*trie.longest_match(addr("10.1.2.3")), 4);
    CHECK_EQ(*trie.longest_match(addr("10.1.2.4")), 3);
    CHECK_EQ(trie.size(), std::size_t{4});

    // Overwriting an existing prefix must not change the entry count.
    trie.insert(pfx("10.1.0.0/16"), 30);
    CHECK_EQ(trie.size(), std::size_t{4});
    CHECK_EQ(*trie.longest_match(addr("10.1.9.9")), 30);

    CHECK(trie.exact_match(pfx("10.1.0.0/16")).has_value());
    CHECK_EQ(*trie.exact_match(pfx("10.1.0.0/16")), 30);
    CHECK(!trie.exact_match(pfx("10.1.0.0/24")).has_value());

    CHECK(trie.erase(pfx("10.1.0.0/16")));
    CHECK(!trie.erase(pfx("10.1.0.0/16")));
    CHECK_EQ(*trie.longest_match(addr("10.1.9.9")), 2);
    CHECK_EQ(trie.size(), std::size_t{3});

    trie.clear();
    CHECK(trie.empty());
    CHECK(!trie.longest_match(addr("10.1.9.9")).has_value());
}

TEST_CASE(trie_matches_brute_force_oracle) {
    std::mt19937_64 rng(12345);
    std::uniform_int_distribution<int> length_dist(0, 32);
    std::uniform_int_distribution<std::uint32_t> address_dist(0, 0xFFFFFFFFu);

    struct Entry {
        IpPrefix prefix;
        int value;
    };
    std::vector<Entry> entries;
    std::set<std::pair<std::uint32_t, int>> seen;
    PrefixTrie<int> trie;

    while (entries.size() < 300) {
        const int length = length_dist(rng);
        const IpPrefix prefix = make_prefix(address_dist(rng), static_cast<std::uint8_t>(length));
        if (!seen.insert({prefix.network, static_cast<int>(prefix.length)}).second) {
            continue;
        }
        const int value = static_cast<int>(entries.size()) + 1;
        entries.push_back(Entry{prefix, value});
        trie.insert(prefix, value);
    }

    const auto oracle = [&entries](Ipv4 ip) -> std::optional<int> {
        std::optional<int> best;
        int best_length = -1;
        for (const Entry& entry : entries) {
            if (entry.value == 0) {
                continue;
            }
            const int length = static_cast<int>(entry.prefix.length);
            if (length > best_length && prefix_contains_ip(entry.prefix, ip)) {
                best_length = length;
                best = entry.value;
            }
        }
        return best;
    };

    for (int i = 0; i < 3000; ++i) {
        const Ipv4 ip = address_dist(rng);
        const std::optional<int> expected = oracle(ip);
        const std::optional<int> actual = trie.longest_match(ip);
        CHECK_EQ(actual.has_value(), expected.has_value());
        if (expected.has_value()) {
            CHECK_EQ(*actual, *expected);
        }
    }

    // Erase every other entry and compare again.
    for (std::size_t i = 0; i < entries.size(); i += 2) {
        CHECK(trie.erase(entries[i].prefix));
        entries[i].value = 0;
    }
    for (int i = 0; i < 1500; ++i) {
        const Ipv4 ip = address_dist(rng);
        const std::optional<int> expected = oracle(ip);
        const std::optional<int> actual = trie.longest_match(ip);
        CHECK_EQ(actual.has_value(), expected.has_value());
        if (expected.has_value()) {
            CHECK_EQ(*actual, *expected);
        }
    }
}
