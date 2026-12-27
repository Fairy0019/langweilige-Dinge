#include "test_framework.hpp"

#include "prefix/ipv6.hpp"
#include "prefix/ipv6_trie.hpp"

#include <cstdint>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using namespace prefix;

namespace {

std::optional<Ipv6> addr6(const char* text) {
    return parse_ipv6(text);
}

Ipv6 must_ipv6(const char* text) {
    const std::optional<Ipv6> parsed = parse_ipv6(text);
    CHECK(parsed.has_value());
    return *parsed;
}

Ipv6Prefix must_prefix(const char* text) {
    const std::optional<Ipv6Prefix> parsed = parse_ipv6_prefix(text);
    CHECK(parsed.has_value());
    return *parsed;
}

template <class Function>
bool throws_invalid_argument(Function&& function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

} // namespace

TEST_CASE(ipv6_parse_and_format_roundtrip) {
    CHECK(format_ipv6(must_ipv6("::")) == "::");
    CHECK(format_ipv6(must_ipv6("0:0:0:0:0:0:0:0")) == "::");
    CHECK(format_ipv6(must_ipv6("::1")) == "::1");
    CHECK(format_ipv6(must_ipv6("1::")) == "1::");
    CHECK(format_ipv6(must_ipv6("2001:0db8:0000:0000:0000:0000:0000:0001")) == "2001:db8::1");
    CHECK(format_ipv6(must_ipv6("2001:db8:0:0:1:0:0:1")) == "2001:db8::1:0:0:1");
    CHECK(format_ipv6(must_ipv6("2001:db8:0:1:1:1:1:1")) == "2001:db8:0:1:1:1:1:1");
    CHECK(format_ipv6(must_ipv6("1:2:3:4:5:6:7::")) == "1:2:3:4:5:6:7:0");
    CHECK(format_ipv6(must_ipv6("FE80:0:0:0:0:0:0:1")) == "fe80::1");
    CHECK(format_ipv6(must_ipv6("2001:DB8:AAAA:BBBB:CCCC:DDDD:EEEE:FFFF")) ==
          "2001:db8:aaaa:bbbb:cccc:dddd:eeee:ffff");

    CHECK(!addr6("").has_value());
    CHECK(!addr6(":").has_value());
    CHECK(!addr6(":::").has_value());
    CHECK(!addr6("1::2::3").has_value());
    CHECK(!addr6("2001:db8::1::").has_value());
    CHECK(!addr6("12345::").has_value());
    CHECK(!addr6("1:2:3:4:5:6:7").has_value());
    CHECK(!addr6("1:2:3:4:5:6:7:8:9").has_value());
    CHECK(!addr6("::1:2:3:4:5:6:7:8").has_value());
    CHECK(!addr6("gggg::1").has_value());
    CHECK(!addr6("1:2:3:4:5:6:7:8:").has_value());
}

TEST_CASE(ipv6_prefix_parse_normalize_and_contains) {
    const Ipv6Prefix masked = must_prefix("2001:db8:abcd::1/32");
    CHECK(format_ipv6_prefix(masked) == "2001:db8::/32");
    CHECK(format_ipv6_prefix(must_prefix("::/0")) == "::/0");
    CHECK(format_ipv6_prefix(must_prefix("2001:db8:1:2:3:4:5:6/64")) == "2001:db8:1:2::/64");
    CHECK(format_ipv6_prefix(must_prefix("2001:db8::1/128")) == "2001:db8::1/128");
    CHECK(format_ipv6_prefix(must_prefix("2001:db8::1/127")) == "2001:db8::/127");

    CHECK(!parse_ipv6_prefix("2001:db8::").has_value());
    CHECK(!parse_ipv6_prefix("2001:db8::/129").has_value());
    CHECK(!parse_ipv6_prefix("2001:db8::/-1").has_value());
    CHECK(!parse_ipv6_prefix("2001:db8::/abc").has_value());
    CHECK(!parse_ipv6_prefix("2001:db8::/064").has_value());

    const Ipv6Prefix outer = must_prefix("2001:db8::/32");
    const Ipv6Prefix inner = must_prefix("2001:db8:1:2::/64");
    CHECK(prefix_contains(outer, inner));
    CHECK(!prefix_contains(inner, outer));
    CHECK(prefix_contains(outer, outer));
    CHECK(!prefix_contains(outer, must_prefix("2001:db9::/32")));
    CHECK(prefix_contains(must_prefix("::/0"), inner));
    CHECK(prefix_contains_ip(outer, must_ipv6("2001:db8:ffff::1")));
    CHECK(!prefix_contains_ip(outer, must_ipv6("2001:db9::1")));
}

TEST_CASE(ipv6_trie_longest_prefix_match) {
    Ipv6Trie<std::string> trie;
    CHECK(trie.empty());
    CHECK(!trie.longest_match(must_ipv6("2001:db8::1")).has_value());

    trie.insert(must_prefix("::/0"), "default");
    trie.insert(must_prefix("2001:db8::/32"), "isp");
    trie.insert(must_prefix("2001:db8:1::/48"), "branch");
    trie.insert(must_prefix("2001:db8:1:2::/64"), "lan");
    trie.insert(must_prefix("2001:db8:1:2::42/128"), "host");
    CHECK_EQ(trie.size(), std::size_t{5});

    CHECK(*trie.longest_match(must_ipv6("fe80::1")) == "default");
    CHECK(*trie.longest_match(must_ipv6("2001:db8:2::1")) == "isp");
    CHECK(*trie.longest_match(must_ipv6("2001:db8:1:3::1")) == "branch");
    CHECK(*trie.longest_match(must_ipv6("2001:db8:1:2::99")) == "lan");
    CHECK(*trie.longest_match(must_ipv6("2001:db8:1:2::42")) == "host");
    CHECK(*trie.longest_match(must_ipv6("::1")) == "default");

    trie.insert(must_prefix("2001:db8:1::/48"), "branch-new");
    CHECK_EQ(trie.size(), std::size_t{5});
    CHECK(*trie.longest_match(must_ipv6("2001:db8:1:3::1")) == "branch-new");

    CHECK(trie.exact_match(must_prefix("2001:db8:1:2::/64")).has_value());
    CHECK(*trie.exact_match(must_prefix("2001:db8:1:2::/64")) == "lan");
    CHECK(!trie.exact_match(must_prefix("2001:db8:1:2::/65")).has_value());

    CHECK(trie.erase(must_prefix("2001:db8:1::/48")));
    CHECK(!trie.erase(must_prefix("2001:db8:1::/48")));
    CHECK(*trie.longest_match(must_ipv6("2001:db8:1:3::1")) == "isp");
    CHECK_EQ(trie.size(), std::size_t{4});

    trie.clear();
    CHECK(trie.empty());
    CHECK(!trie.longest_match(must_ipv6("2001:db8::1")).has_value());
}

TEST_CASE(ipv6_trie_matches_brute_force_oracle) {
    std::mt19937_64 rng(2026);
    std::uniform_int_distribution<int> length_dist(0, 128);
    std::uniform_int_distribution<std::uint32_t> hextet_dist(0, 0xFFFFu);

    struct Entry {
        Ipv6Prefix prefix;
        int value = 0;
    };
    std::vector<Entry> entries;
    std::set<std::string> seen;
    Ipv6Trie<int> trie;
    while (entries.size() < 120) {
        Ipv6 address;
        for (std::size_t i = 0; i < 8; ++i) {
            address.hextets[i] = static_cast<std::uint16_t>(hextet_dist(rng));
        }
        const Ipv6Prefix prefix =
            make_ipv6_prefix(address, static_cast<std::uint8_t>(length_dist(rng)));
        const std::string key = format_ipv6_prefix(prefix);
        if (!seen.insert(key).second) {
            continue;
        }
        const int value = static_cast<int>(entries.size()) + 1;
        entries.push_back(Entry{prefix, value});
        trie.insert(prefix, value);
    }

    const auto oracle = [&entries](const Ipv6& ip) -> std::optional<int> {
        std::optional<int> best;
        int best_length = -1;
        for (const Entry& entry : entries) {
            const int length = static_cast<int>(entry.prefix.length);
            if (length > best_length && prefix_contains_ip(entry.prefix, ip)) {
                best_length = length;
                best = entry.value;
            }
        }
        return best;
    };

    for (int i = 0; i < 800; ++i) {
        Ipv6 address;
        for (std::size_t h = 0; h < 8; ++h) {
            address.hextets[h] = static_cast<std::uint16_t>(hextet_dist(rng));
        }
        const std::optional<int> expected = oracle(address);
        const std::optional<int> actual = trie.longest_match(address);
        CHECK_EQ(actual.has_value(), expected.has_value());
        if (expected.has_value()) {
            CHECK_EQ(*actual, *expected);
        }
    }

    for (std::size_t i = 0; i < entries.size(); i += 2) {
        CHECK(trie.erase(entries[i].prefix));
        entries[i].value = 0; // mark erased for the oracle
    }
    for (int i = 0; i < 500; ++i) {
        Ipv6 address;
        for (std::size_t h = 0; h < 8; ++h) {
            address.hextets[h] = static_cast<std::uint16_t>(hextet_dist(rng));
        }
        std::optional<int> expected;
        int best_length = -1;
        for (const Entry& entry : entries) {
            if (entry.value == 0) {
                continue;
            }
            const int length = static_cast<int>(entry.prefix.length);
            if (length > best_length && prefix_contains_ip(entry.prefix, address)) {
                best_length = length;
                expected = entry.value;
            }
        }
        const std::optional<int> actual = trie.longest_match(address);
        CHECK_EQ(actual.has_value(), expected.has_value());
        if (expected.has_value()) {
            CHECK_EQ(*actual, *expected);
        }
    }
}

TEST_CASE(ipv6_rejects_invalid_prefix_length) {
    Ipv6Trie<int> trie;
    const Ipv6 address = must_ipv6("2001:db8::1");
    CHECK(throws_invalid_argument([&] { (void)make_ipv6_prefix(address, 129); }));
    CHECK(throws_invalid_argument([&] {
        trie.insert(Ipv6Prefix{address, 129}, 1);
    }));
    CHECK(throws_invalid_argument([&] {
        (void)trie.exact_match(Ipv6Prefix{address, 129});
    }));
    CHECK(throws_invalid_argument([&] {
        (void)trie.erase(Ipv6Prefix{address, 129});
    }));
}
