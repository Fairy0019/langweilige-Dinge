#include "test_framework.hpp"

#include "prefix/level.hpp"

#include <cstdint>
#include <string>

using namespace prefix;

namespace {

void expect_level_error(const std::string& text, const std::string& needle) {
    try {
        (void)parse_level(text);
    } catch (const LevelError& e) {
        const std::string message = e.what();
        CHECK(message.find(needle) != std::string::npos);
        return;
    }
    CHECK(false && "expected LevelError");
}

} // namespace

TEST_CASE(default_level_parses) {
    const Level level = parse_level(default_level_text());
    CHECK(level.name == "vlsm-101");
    CHECK_EQ(static_cast<int>(level.base_block.length), 22);
    CHECK_EQ(format_prefix(level.base_block), "192.168.0.0/22");
    CHECK_EQ(level.requests.size(), std::size_t{6});
    CHECK(level.requests[0].name == "hq");
    CHECK_EQ(level.requests[0].required_hosts, std::uint64_t{200});
    CHECK(level.requests[1].name == "branch-a");
    CHECK_EQ(level.requests[1].required_hosts, std::uint64_t{100});
    CHECK(level.requests[2].name == "branch-b");
    CHECK(level.requests[3].name == "dmz");
    CHECK_EQ(level.requests[3].required_hosts, std::uint64_t{25});
    CHECK(level.requests[4].name == "guest");
    CHECK_EQ(level.requests[4].required_hosts, std::uint64_t{10});
    CHECK(level.requests[5].name == "wan-link");
    CHECK_EQ(level.requests[5].required_hosts, std::uint64_t{2});
}

TEST_CASE(level_parser_handles_comments_and_crlf) {
    const std::string text =
        "# tiny level\r\n"
        "name tiny\r\n"
        "\r\n"
        "base 10.0.0.0/24 # base block\r\n"
        "subnet a 50\r\n"
        "subnet b 10\r\n";

    const Level level = parse_level(text);
    CHECK(level.name == "tiny");
    CHECK_EQ(format_prefix(level.base_block), "10.0.0.0/24");
    CHECK_EQ(level.requests.size(), std::size_t{2});
    CHECK(level.requests[0].name == "a");
    CHECK_EQ(level.requests[0].required_hosts, std::uint64_t{50});
    CHECK(level.requests[1].name == "b");
    CHECK_EQ(level.requests[1].required_hosts, std::uint64_t{10});
}

TEST_CASE(level_parser_rejects_bad_input) {
    expect_level_error("bogus x\n", "line 1");
    expect_level_error("subnet a 10\n", "no base block");
    expect_level_error("base 10.0.0.0/24\n", "no subnet requests");
    expect_level_error("base 10.0.0.0/33\n", "invalid base prefix");
    expect_level_error("base 10.0.0.0/31\nsubnet a 1\n", "/30 or larger");
    expect_level_error("base 10.0.0.0/24\nsubnet a 10\nsubnet a 20\n", "duplicate");
    expect_level_error("base 10.0.0.0/24\nsubnet a 0\n", "positive integer");
    expect_level_error("base 10.0.0.0/24\nsubnet a -5\n", "positive integer");
    expect_level_error("base 10.0.0.0/24\nsubnet a 10 20\n", "usage");
    expect_level_error("name\nbase 10.0.0.0/24\nsubnet a 1\n", "name requires");
}

TEST_CASE(level_loader_reports_missing_file) {
    try {
        (void)load_level_file("definitely_missing_level_file.net");
    } catch (const LevelError& e) {
        const std::string message = e.what();
        CHECK(message.find("cannot open") != std::string::npos);
        return;
    }
    CHECK(false && "expected LevelError");
}
