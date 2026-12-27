#include "prefix/ipv6.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace prefix {
namespace {

bool parse_hextet(std::string_view text, std::uint16_t& out) {
    if (text.empty() || text.size() > 4) {
        return false;
    }
    std::uint32_t value = 0;
    for (const char ch : text) {
        std::uint32_t digit = 0;
        if (ch >= '0' && ch <= '9') {
            digit = static_cast<std::uint32_t>(ch - '0');
        } else if (ch >= 'a' && ch <= 'f') {
            digit = static_cast<std::uint32_t>(ch - 'a' + 10);
        } else if (ch >= 'A' && ch <= 'F') {
            digit = static_cast<std::uint32_t>(ch - 'A' + 10);
        } else {
            return false;
        }
        value = value * 16u + digit;
    }
    out = static_cast<std::uint16_t>(value);
    return true;
}

bool parse_groups(std::string_view text, std::vector<std::uint16_t>& out) {
    out.clear();
    if (text.empty()) {
        return true;
    }
    std::size_t start = 0;
    for (;;) {
        const std::size_t colon = text.find(':', start);
        const std::string_view token =
            colon == std::string_view::npos ? text.substr(start) : text.substr(start, colon - start);
        std::uint16_t value = 0;
        if (!parse_hextet(token, value)) {
            return false;
        }
        out.push_back(value);
        if (colon == std::string_view::npos) {
            break;
        }
        start = colon + 1;
    }
    return true;
}

std::string format_hextet(std::uint16_t value) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string result;
    bool started = false;
    for (int shift = 12; shift >= 0; shift -= 4) {
        const auto digit = static_cast<unsigned>((value >> shift) & 0xFu);
        if (digit != 0 || started || shift == 0) {
            result.push_back(kDigits[digit]);
            started = true;
        }
    }
    return result;
}

} // namespace

std::optional<Ipv6> parse_ipv6(std::string_view text) {
    if (text.empty()) {
        return std::nullopt;
    }
    Ipv6 result;
    const std::size_t double_colon = text.find("::");
    if (double_colon != std::string_view::npos) {
        if (text.find("::", double_colon + 2) != std::string_view::npos) {
            return std::nullopt; // more than one "::"
        }
        const std::string_view left = text.substr(0, double_colon);
        const std::string_view right = text.substr(double_colon + 2);
        std::vector<std::uint16_t> left_groups;
        std::vector<std::uint16_t> right_groups;
        if (!parse_groups(left, left_groups) || !parse_groups(right, right_groups)) {
            return std::nullopt;
        }
        if (left_groups.size() + right_groups.size() >= 8) {
            return std::nullopt; // "::" must compress at least one group
        }
        for (std::size_t i = 0; i < left_groups.size(); ++i) {
            result.hextets[i] = left_groups[i];
        }
        const std::size_t right_start = 8 - right_groups.size();
        for (std::size_t i = 0; i < right_groups.size(); ++i) {
            result.hextets[right_start + i] = right_groups[i];
        }
        return result;
    }

    std::vector<std::uint16_t> groups;
    if (!parse_groups(text, groups) || groups.size() != 8) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < 8; ++i) {
        result.hextets[i] = groups[i];
    }
    return result;
}

std::string format_ipv6(const Ipv6& ip) {
    std::size_t best_start = 8;
    std::size_t best_length = 0;
    for (std::size_t i = 0; i < 8;) {
        if (ip.hextets[i] != 0) {
            ++i;
            continue;
        }
        std::size_t j = i;
        while (j < 8 && ip.hextets[j] == 0) {
            ++j;
        }
        if (j - i > best_length) {
            best_length = j - i;
            best_start = i;
        }
        i = j;
    }
    if (best_length < 2) {
        best_start = 8;
        best_length = 0;
    }

    std::string out;
    for (std::size_t i = 0; i < 8; ++i) {
        if (i == best_start && best_length >= 2) {
            out += "::";
            i += best_length - 1;
            continue;
        }
        if (!out.empty() && out.back() != ':') {
            out.push_back(':');
        }
        out += format_hextet(ip.hextets[i]);
    }
    return out;
}

Ipv6Prefix make_ipv6_prefix(const Ipv6& ip, std::uint8_t length) {
    if (length > 128) {
        throw std::invalid_argument("IPv6 prefix length must be in [0, 128]");
    }
    Ipv6Prefix result;
    result.network = ip;
    result.length = length;
    for (std::size_t h = 0; h < 8; ++h) {
        const int start = static_cast<int>(h) * 16;
        if (start >= static_cast<int>(length)) {
            result.network.hextets[h] = 0;
        } else if (start + 16 > static_cast<int>(length)) {
            const int keep = static_cast<int>(length) - start;
            result.network.hextets[h] &=
                static_cast<std::uint16_t>(0xFFFFu << (16 - keep));
        }
    }
    return result;
}

std::optional<Ipv6Prefix> parse_ipv6_prefix(std::string_view text) {
    const std::size_t slash = text.find('/');
    if (slash == std::string_view::npos) {
        return std::nullopt;
    }
    const std::optional<Ipv6> ip = parse_ipv6(text.substr(0, slash));
    if (!ip.has_value()) {
        return std::nullopt;
    }
    const std::string_view length_text = text.substr(slash + 1);
    if (length_text.empty() || length_text.size() > 3) {
        return std::nullopt;
    }
    if (length_text.size() > 1 && length_text.front() == '0') {
        return std::nullopt;
    }
    unsigned length = 0;
    for (const char ch : length_text) {
        if (ch < '0' || ch > '9') {
            return std::nullopt;
        }
        length = length * 10u + static_cast<unsigned>(ch - '0');
    }
    if (length > 128u) {
        return std::nullopt;
    }
    return make_ipv6_prefix(*ip, static_cast<std::uint8_t>(length));
}

std::string format_ipv6_prefix(const Ipv6Prefix& prefix) {
    return format_ipv6(prefix.network) + "/" + std::to_string(prefix.length);
}

bool prefix_contains(const Ipv6Prefix& outer, const Ipv6Prefix& inner) {
    if (inner.length < outer.length) {
        return false;
    }
    return prefix_contains_ip(outer, inner.network);
}

bool prefix_contains_ip(const Ipv6Prefix& prefix, const Ipv6& ip) {
    for (int i = 0; i < static_cast<int>(prefix.length); ++i) {
        const auto hextet = static_cast<std::size_t>(i / 16);
        const int shift = 15 - (i % 16);
        const unsigned outer_bit = (prefix.network.hextets[hextet] >> shift) & 1u;
        const unsigned inner_bit = (ip.hextets[hextet] >> shift) & 1u;
        if (outer_bit != inner_bit) {
            return false;
        }
    }
    return true;
}

} // namespace prefix
