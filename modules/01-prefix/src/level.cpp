#include "prefix/level.hpp"

#include <cerrno>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace prefix {
namespace {

std::string_view trim(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0) {
        text.remove_suffix(1);
    }
    return text;
}

std::vector<std::string_view> split_tokens(std::string_view line) {
    std::vector<std::string_view> tokens;
    std::size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i])) != 0) {
            ++i;
        }
        if (i >= line.size()) {
            break;
        }
        std::size_t j = i;
        while (j < line.size() && std::isspace(static_cast<unsigned char>(line[j])) == 0) {
            ++j;
        }
        tokens.push_back(line.substr(i, j - i));
        i = j;
    }
    return tokens;
}

bool parse_u64_strict(std::string_view text, std::uint64_t& out) {
    if (text.empty()) {
        return false;
    }
    for (const char ch : text) {
        if (ch < '0' || ch > '9') {
            return false;
        }
    }
    const std::string copy(text);
    char* end = nullptr;
    errno = 0;
    const unsigned long long value = std::strtoull(copy.c_str(), &end, 10);
    if (errno == ERANGE || end != copy.c_str() + copy.size()) {
        return false;
    }
    out = static_cast<std::uint64_t>(value);
    return true;
}

[[noreturn]] void fail(int line_number, const std::string& message) {
    throw LevelError("line " + std::to_string(line_number) + ": " + message);
}

} // namespace

Level parse_level(std::string_view text) {
    Level level;
    level.name = "unnamed";
    bool has_base = false;

    std::size_t position = 0;
    int line_number = 0;
    while (position <= text.size()) {
        const std::size_t newline = text.find('\n', position);
        std::string_view line = (newline == std::string_view::npos)
                                    ? text.substr(position)
                                    : text.substr(position, newline - position);
        ++line_number;

        const std::size_t hash = line.find('#');
        if (hash != std::string_view::npos) {
            line = line.substr(0, hash);
        }
        line = trim(line);

        if (!line.empty()) {
            const std::vector<std::string_view> tokens = split_tokens(line);
            const std::string_view command = tokens[0];

            if (command == "name") {
                const std::string_view rest = trim(line.substr(command.size()));
                if (rest.empty()) {
                    fail(line_number, "name requires a value");
                }
                level.name = std::string(rest);
            } else if (command == "base") {
                if (tokens.size() != 2) {
                    fail(line_number, "usage: base <cidr>");
                }
                const std::optional<IpPrefix> base = parse_prefix(tokens[1]);
                if (!base.has_value()) {
                    fail(line_number, "invalid base prefix: " + std::string(tokens[1]));
                }
                if (base->length > 30) {
                    fail(line_number, "base block must be /30 or larger");
                }
                level.base_block = *base;
                has_base = true;
            } else if (command == "subnet") {
                if (tokens.size() != 3) {
                    fail(line_number, "usage: subnet <name> <required_hosts>");
                }
                std::uint64_t hosts = 0;
                if (!parse_u64_strict(tokens[2], hosts) || hosts == 0) {
                    fail(line_number, "required hosts must be a positive integer");
                }
                const std::string name(tokens[1]);
                for (const SubnetRequest& existing : level.requests) {
                    if (existing.name == name) {
                        fail(line_number, "duplicate subnet name: " + name);
                    }
                }
                level.requests.push_back(SubnetRequest{name, hosts});
            } else {
                fail(line_number, "unknown command: " + std::string(command));
            }
        }

        if (newline == std::string_view::npos) {
            break;
        }
        position = newline + 1;
    }

    if (!has_base) {
        throw LevelError("level has no base block (use: base <cidr>)");
    }
    if (level.requests.empty()) {
        throw LevelError("level has no subnet requests (use: subnet <name> <required_hosts>)");
    }
    return level;
}

Level load_level_file(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw LevelError("cannot open level file: " + path);
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return parse_level(buffer.str());
}

const std::string& default_level_text() {
    static const std::string text = R"(
# vlsm-101: plan a small branch network inside one /22
name vlsm-101

base 192.168.0.0/22

subnet hq 200
subnet branch-a 100
subnet branch-b 100
subnet dmz 25
subnet guest 10
subnet wan-link 2
)";
    return text;
}

} // namespace prefix
