#pragma once

#include "prefix/ip.hpp"

#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace prefix {

struct SubnetRequest {
    std::string name;
    std::uint64_t required_hosts = 0;
};

struct Level {
    std::string name;
    IpPrefix base_block;
    std::vector<SubnetRequest> requests;
};

class LevelError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Line-based level format:
//   name <text>
//   base <cidr>
//   subnet <name> <required_hosts>
// '#' starts a comment. Base block must be /30 or larger.
Level parse_level(std::string_view text);
Level load_level_file(const std::string& path);
const std::string& default_level_text();

} // namespace prefix
