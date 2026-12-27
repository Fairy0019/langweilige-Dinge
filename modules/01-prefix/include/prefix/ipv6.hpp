#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace prefix {

struct Ipv6 {
    std::array<std::uint16_t, 8> hextets{};

    friend bool operator==(const Ipv6&, const Ipv6&) = default;
};

struct Ipv6Prefix {
    Ipv6 network;
    std::uint8_t length = 0;

    friend bool operator==(const Ipv6Prefix&, const Ipv6Prefix&) = default;
};

// Parses an IPv6 address written as colon-separated hex groups, with at
// most one "::" compression (which must stand for at least one zero group).
// Embedded IPv4 forms are not supported.
std::optional<Ipv6> parse_ipv6(std::string_view text);

// RFC 5952 canonical text form: lowercase, no leading zeros in a group,
// the longest run (>= 2, first on ties) of zero groups compressed to "::".
std::string format_ipv6(const Ipv6& ip);

// Masks all bits after `length` and throws std::invalid_argument if > 128.
Ipv6Prefix make_ipv6_prefix(const Ipv6& ip, std::uint8_t length);

// Parses "address/length" and normalizes host bits to zero.
std::optional<Ipv6Prefix> parse_ipv6_prefix(std::string_view text);
std::string format_ipv6_prefix(const Ipv6Prefix& prefix);

bool prefix_contains(const Ipv6Prefix& outer, const Ipv6Prefix& inner);
bool prefix_contains_ip(const Ipv6Prefix& prefix, const Ipv6& ip);

} // namespace prefix
