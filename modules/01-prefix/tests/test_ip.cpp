#include "test_framework.hpp"

#include "prefix/ip.hpp"

#include <cstdint>
#include <optional>
#include <string>

using namespace prefix;

TEST_CASE(ipv4_parse_and_format) {
    const std::optional<Ipv4> zero = parse_ipv4("0.0.0.0");
    CHECK(zero.has_value());
    CHECK_EQ(*zero, 0u);

    const std::optional<Ipv4> max = parse_ipv4("255.255.255.255");
    CHECK(max.has_value());
    CHECK_EQ(*max, 0xFFFFFFFFu);

    const std::optional<Ipv4> ten = parse_ipv4("10.0.1.10");
    CHECK(ten.has_value());
    CHECK_EQ(*ten, 0x0A00010Au);

    const std::optional<Ipv4> local = parse_ipv4("192.168.1.1");
    CHECK(local.has_value());
    CHECK_EQ(*local, 0xC0A80101u);

    CHECK(format_ipv4(0x0A00010Au) == "10.0.1.10");
    CHECK(format_ipv4(0xFFFFFFFFu) == "255.255.255.255");
    CHECK(format_ipv4(0u) == "0.0.0.0");

    CHECK(!parse_ipv4("").has_value());
    CHECK(!parse_ipv4("1.2.3").has_value());
    CHECK(!parse_ipv4("1.2.3.4.5").has_value());
    CHECK(!parse_ipv4("256.0.0.1").has_value());
    CHECK(!parse_ipv4("1.2.3.-1").has_value());
    CHECK(!parse_ipv4("a.b.c.d").has_value());
    CHECK(!parse_ipv4("1.2.3.4/24").has_value());
    CHECK(!parse_ipv4("01.2.3.4").has_value());
    CHECK(!parse_ipv4("1.2.3.4.").has_value());
    CHECK(!parse_ipv4("1.2.3.").has_value());
}

TEST_CASE(prefix_parse_and_contains) {
    const std::optional<IpPrefix> parsed = parse_prefix("10.0.1.5/16");
    CHECK(parsed.has_value());
    CHECK_EQ(parsed->network, 0x0A000000u);
    CHECK_EQ(static_cast<int>(parsed->length), 16);
    CHECK(format_prefix(*parsed) == "10.0.0.0/16");

    const std::optional<IpPrefix> default_route = parse_prefix("0.0.0.0/0");
    CHECK(default_route.has_value());
    CHECK_EQ(static_cast<int>(default_route->length), 0);
    CHECK(format_prefix(*default_route) == "0.0.0.0/0");

    CHECK_EQ(mask_for_length(0), 0u);
    CHECK_EQ(mask_for_length(1), 0x80000000u);
    CHECK_EQ(mask_for_length(8), 0xFF000000u);
    CHECK_EQ(mask_for_length(24), 0xFFFFFF00u);
    CHECK_EQ(mask_for_length(32), 0xFFFFFFFFu);

    CHECK(!parse_prefix("10.0.0.0/33").has_value());
    CHECK(!parse_prefix("10.0.0.0").has_value());
    CHECK(!parse_prefix("10.0.0.0/-1").has_value());
    CHECK(!parse_prefix("10.0.0.0/abc").has_value());
    CHECK(!parse_prefix("10.0.0.0/").has_value());
    CHECK(!parse_prefix("10.0.0.0/024").has_value());

    const Ipv4 ip_a = parse_ipv4("10.0.0.0").value();
    const Ipv4 ip_b = parse_ipv4("10.1.2.0").value();
    const Ipv4 ip_c = parse_ipv4("11.0.0.0").value();
    const IpPrefix a = make_prefix(ip_a, 8);
    const IpPrefix b = make_prefix(ip_b, 24);
    const IpPrefix c = make_prefix(ip_c, 8);

    CHECK(prefix_contains(a, b));
    CHECK(!prefix_contains(b, a));
    CHECK(prefix_contains(a, a));
    CHECK(!prefix_contains(a, c));
    CHECK(prefix_contains(*default_route, c));
    CHECK(prefix_contains_ip(a, parse_ipv4("10.255.0.1").value()));
    CHECK(!prefix_contains_ip(a, parse_ipv4("11.0.0.1").value()));

    CHECK_EQ(prefix_size(*default_route), std::uint64_t{4294967296ull});
    CHECK_EQ(prefix_size(b), std::uint64_t{256});
    CHECK_EQ(prefix_size(make_prefix(parse_ipv4("1.2.3.4").value(), 32)), std::uint64_t{1});
}
