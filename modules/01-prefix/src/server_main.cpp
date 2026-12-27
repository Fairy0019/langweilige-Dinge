#include "prefix/arena_server.hpp"
#include "prefix/level.hpp"

#include <chrono>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>

namespace {

void print_usage(const char* program) {
    std::cout << "Usage: " << program << " [options]\n"
              << "\n"
              << "Options:\n"
              << "  --port <N>                 TCP port (default 5555; 0 = ephemeral)\n"
              << "  --level <file>             VLSM level file (default: built-in vlsm-101)\n"
              << "  --heartbeat-timeout <ms>   drop idle sessions after this timeout (default 5000)\n"
              << "  --seed <N>                 session token RNG seed\n"
              << "  --help                     show this help\n";
}

bool parse_u64(const std::string& text, std::uint64_t& out) {
    try {
        std::size_t pos = 0;
        const unsigned long long value = std::stoull(text, &pos, 10);
        if (pos != text.size()) {
            return false;
        }
        out = static_cast<std::uint64_t>(value);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool read_file(const std::string& path, std::string& out) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return false;
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    out = buffer.str();
    return true;
}

} // namespace

int main(int argc, char** argv) {
    prefix::net::ArenaConfig config;
    config.port = 5555;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            print_usage(argv[0]);
            return 0;
        }
        if (arg == "--port") {
            std::uint64_t value = 0;
            if (i + 1 >= argc || !parse_u64(argv[++i], value) || value > 65535) {
                std::cerr << "error: --port requires an integer in [0, 65535]\n";
                return 2;
            }
            config.port = static_cast<std::uint16_t>(value);
        } else if (arg == "--level") {
            if (i + 1 >= argc) {
                std::cerr << "error: --level requires a file path\n";
                return 2;
            }
            if (!read_file(argv[++i], config.level_text)) {
                std::cerr << "error: cannot read level file: " << argv[i] << "\n";
                return 1;
            }
        } else if (arg == "--heartbeat-timeout") {
            std::uint64_t value = 0;
            if (i + 1 >= argc || !parse_u64(argv[++i], value) || value == 0) {
                std::cerr << "error: --heartbeat-timeout requires a positive integer\n";
                return 2;
            }
            config.heartbeat_timeout_ms = static_cast<int>(value);
        } else if (arg == "--seed") {
            if (i + 1 >= argc || !parse_u64(argv[++i], config.seed)) {
                std::cerr << "error: --seed requires a non-negative integer\n";
                return 2;
            }
        } else {
            std::cerr << "error: unknown option " << arg << "\n";
            print_usage(argv[0]);
            return 2;
        }
    }

    try {
        prefix::net::ArenaServer server(config);
        std::string error;
        if (!server.start(&error)) {
            std::cerr << "error: " << error << "\n";
            return 1;
        }
        const std::string level_name =
            config.level_text.empty() ? std::string("vlsm-101") : prefix::parse_level(config.level_text).name;
        std::cout << "Prefix Arena authoritative server\n"
                  << "Listening on 0.0.0.0:" << server.port() << " (level: " << level_name << ")\n"
                  << "Protocol: 4-byte big-endian length + text payload; heartbeat timeout "
                  << config.heartbeat_timeout_ms << " ms\n"
                  << "Connect with: prefix_client --host 127.0.0.1 --port " << server.port()
                  << " --name alice\n"
                  << "Press Ctrl+C to stop.\n";
        std::cout.flush();
        for (;;) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
}
