#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace prefix {

using Ipv4 = std::uint32_t;

struct IpPrefix {
    Ipv4 network = 0;
    std::uint8_t length = 0;

    friend bool operator==(const IpPrefix&, const IpPrefix&) = default;
};

// Strict dotted-quad parser: exactly four decimal octets in [0, 255],
// no leading zeros, no extra characters.
std::optional<Ipv4> parse_ipv4(std::string_view text);
std::string format_ipv4(Ipv4 ip);

// Returns the netmask for a prefix length in [0, 32].
Ipv4 mask_for_length(std::uint8_t length);

// Masks off any host bits. Throws std::invalid_argument if length > 32.
IpPrefix make_prefix(Ipv4 ip, std::uint8_t length);

// Parses "a.b.c.d/len" and normalizes host bits to zero.
std::optional<IpPrefix> parse_prefix(std::string_view text);
std::string format_prefix(const IpPrefix& prefix);

bool prefix_contains(const IpPrefix& outer, const IpPrefix& inner);
bool prefix_contains_ip(const IpPrefix& prefix, Ipv4 ip);

// Number of addresses covered by the prefix (2^(32 - length)).
std::uint64_t prefix_size(const IpPrefix& prefix);

} // namespace prefix
