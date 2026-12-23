#include "prefix/ip.hpp"

#include <array>
#include <stdexcept>

namespace prefix {
namespace {

bool parse_octet(std::string_view text, unsigned& out) {
    if (text.empty() || text.size() > 3) {
        return false;
    }
    if (text.size() > 1 && text.front() == '0') {
        return false; // reject leading zeros such as "01"
    }
    unsigned value = 0;
    for (const char ch : text) {
        if (ch < '0' || ch > '9') {
            return false;
        }
        value = value * 10u + static_cast<unsigned>(ch - '0');
    }
    if (value > 255u) {
        return false;
    }
    out = value;
    return true;
}

bool parse_prefix_length(std::string_view text, unsigned& out) {
    if (text.empty() || text.size() > 2) {
        return false;
    }
    if (text.size() > 1 && text.front() == '0') {
        return false;
    }
    unsigned value = 0;
    for (const char ch : text) {
        if (ch < '0' || ch > '9') {
            return false;
        }
        value = value * 10u + static_cast<unsigned>(ch - '0');
    }
    if (value > 32u) {
        return false;
    }
    out = value;
    return true;
}

} // namespace

std::optional<Ipv4> parse_ipv4(std::string_view text) {
    std::array<unsigned, 4> octets{};
    std::size_t start = 0;
    for (std::size_t i = 0; i < octets.size(); ++i) {
        const std::size_t dot = text.find('.', start);
        std::size_t end = 0;
        if (i + 1 < octets.size()) {
            if (dot == std::string_view::npos) {
                return std::nullopt;
            }
            end = dot;
        } else {
            if (dot != std::string_view::npos) {
                return std::nullopt;
            }
            end = text.size();
        }
        if (!parse_octet(text.substr(start, end - start), octets[i])) {
            return std::nullopt;
        }
        start = end + 1;
    }
    return (octets[0] << 24) | (octets[1] << 16) | (octets[2] << 8) | octets[3];
}

std::string format_ipv4(Ipv4 ip) {
    return std::to_string((ip >> 24) & 0xFFu) + "." +
           std::to_string((ip >> 16) & 0xFFu) + "." +
           std::to_string((ip >> 8) & 0xFFu) + "." +
           std::to_string(ip & 0xFFu);
}

Ipv4 mask_for_length(std::uint8_t length) {
    if (length == 0) {
        return 0;
    }
    if (length >= 32) {
        return 0xFFFFFFFFu;
    }
    return 0xFFFFFFFFu << (32 - static_cast<int>(length));
}

IpPrefix make_prefix(Ipv4 ip, std::uint8_t length) {
    if (length > 32) {
        throw std::invalid_argument("prefix length must be in [0, 32]");
    }
    return IpPrefix{ip & mask_for_length(length), length};
}

std::optional<IpPrefix> parse_prefix(std::string_view text) {
    const std::size_t slash = text.find('/');
    if (slash == std::string_view::npos) {
        return std::nullopt;
    }
    const std::optional<Ipv4> ip = parse_ipv4(text.substr(0, slash));
    if (!ip.has_value()) {
        return std::nullopt;
    }
    unsigned length = 0;
    if (!parse_prefix_length(text.substr(slash + 1), length)) {
        return std::nullopt;
    }
    return make_prefix(*ip, static_cast<std::uint8_t>(length));
}

std::string format_prefix(const IpPrefix& prefix) {
    return format_ipv4(prefix.network) + "/" + std::to_string(prefix.length);
}

bool prefix_contains(const IpPrefix& outer, const IpPrefix& inner) {
    if (inner.length < outer.length) {
        return false;
    }
    return (inner.network & mask_for_length(outer.length)) == outer.network;
}

bool prefix_contains_ip(const IpPrefix& prefix, Ipv4 ip) {
    return (ip & mask_for_length(prefix.length)) == prefix.network;
}

std::uint64_t prefix_size(const IpPrefix& prefix) {
    return std::uint64_t{1} << (32 - static_cast<int>(prefix.length));
}

} // namespace prefix
