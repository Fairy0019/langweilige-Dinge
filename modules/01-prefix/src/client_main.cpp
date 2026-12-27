#include "prefix/level.hpp"
#include "prefix/net_protocol.hpp"
#include "prefix/tcp_socket.hpp"
#include "prefix/vlsm.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

struct ClientState {
    prefix::net::TcpSocket socket;
    prefix::net::FrameDecoder decoder;
    std::string name;
    std::string token;
    int id = -1;
    int current_round = 0;
    std::string current_level_text;
    bool got_welcome = false;
    bool got_round = false;
    bool got_scored = false;
    bool got_round_end = false;
    bool closed = false;
};

void print_usage(const char* program) {
    std::cout << "Usage: " << program << " [options]\n"
              << "\n"
              << "Options:\n"
              << "  --host <addr>   server host (default 127.0.0.1)\n"
              << "  --port <N>      server port (default 5555)\n"
              << "  --name <name>   player name (default player)\n"
              << "  --auto          connect, start a round, solve the level optimally, submit and exit\n"
              << "  --help          show this help\n";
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

int parse_int(const std::string& text, int fallback) {
    try {
        return std::stoi(text);
    } catch (const std::exception&) {
        return fallback;
    }
}

bool send_message(ClientState& state, const prefix::net::Message& message) {
    try {
        const std::vector<std::uint8_t> frame = prefix::net::encode_frame(prefix::net::encode_message(message));
        return state.socket.send_all(frame.data(), frame.size());
    } catch (const std::exception& e) {
        std::cerr << "[client] encode error: " << e.what() << "\n";
        return false;
    }
}

void handle_server_message(ClientState& state, const prefix::net::Message& message) {
    std::cout << "[server] " << message.type;
    for (const auto& entry : message.fields) {
        if (entry.first == "level") {
            std::cout << " level=<" << entry.second.size() << " chars>";
        } else if (entry.first == "data") {
            std::cout << " data=<" << entry.second.size() << " chars>";
        } else {
            std::cout << " " << entry.first << "=" << entry.second;
        }
    }
    std::cout << "\n";

    if (message.type == "WELCOME") {
        state.got_welcome = true;
        state.id = parse_int(message.get("id"), -1);
        state.token = message.get("token");
        state.name = message.get("name", state.name);
    } else if (message.type == "ROUND") {
        state.got_round = true;
        state.got_scored = false;
        state.got_round_end = false;
        state.current_round = parse_int(message.get("round"), 0);
        state.current_level_text = message.get("level");
    } else if (message.type == "SCORED") {
        state.got_scored = true;
    } else if (message.type == "ROUND_END") {
        state.got_round_end = true;
    } else if (message.type == "REPLAY") {
        std::cout << message.get("data") << "\n";
    }
}

bool process_incoming(ClientState& state) {
    while (state.decoder.has_frame()) {
        const std::string payload = state.decoder.pop_frame();
        const std::optional<prefix::net::Message> message = prefix::net::decode_message(payload);
        if (!message.has_value()) {
            std::cerr << "[client] bad message from server\n";
            continue;
        }
        handle_server_message(state, *message);
    }
    if (state.decoder.failed()) {
        state.closed = true;
        return false;
    }
    return true;
}

// Reads and prints server messages for up to duration_ms.
bool pump_for(ClientState& state, int duration_ms) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(duration_ms);
    char buffer[4096];
    while (!state.closed) {
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   deadline - std::chrono::steady_clock::now())
                                   .count();
        if (remaining <= 0) {
            break;
        }
        std::size_t received = 0;
        const int wait_ms = static_cast<int>(std::min<long long>(remaining, 50));
        const int status = state.socket.recv_some(buffer, sizeof(buffer), wait_ms, received);
        if (status < 0) {
            state.closed = true;
            return false;
        }
        if (status > 0) {
            if (!state.decoder.feed(std::string_view(buffer, received)) || !process_incoming(state)) {
                state.closed = true;
                return false;
            }
        }
    }
    return true;
}

template <class Predicate>
bool pump_until(ClientState& state, Predicate predicate, int timeout_ms) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    char buffer[4096];
    while (!predicate(state)) {
        if (state.closed) {
            return false;
        }
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   deadline - std::chrono::steady_clock::now())
                                   .count();
        if (remaining <= 0) {
            return false;
        }
        std::size_t received = 0;
        const int wait_ms = static_cast<int>(std::min<long long>(remaining, 50));
        const int status = state.socket.recv_some(buffer, sizeof(buffer), wait_ms, received);
        if (status < 0) {
            state.closed = true;
            return false;
        }
        if (status > 0) {
            if (!state.decoder.feed(std::string_view(buffer, received)) || !process_incoming(state)) {
                state.closed = true;
                return false;
            }
        }
    }
    return true;
}

bool submit_optimal_plan(ClientState& state) {
    if (state.current_level_text.empty()) {
        std::cout << "[client] no round yet; run start first\n";
        return false;
    }
    try {
        const prefix::Level level = prefix::parse_level(state.current_level_text);
        const prefix::VlsmSolution solution = prefix::solve_vlsm(level);
        if (!solution.feasible) {
            std::cout << "[client] solver failed: " << solution.error << "\n";
            return false;
        }
        prefix::net::Message submit;
        submit.type = "SUBMIT";
        for (const prefix::SubnetAllocation& allocation : solution.allocations) {
            submit.fields[allocation.subnet] = prefix::format_prefix(allocation.prefix);
        }
        return send_message(state, submit);
    } catch (const std::exception& e) {
        std::cout << "[client] auto solve error: " << e.what() << "\n";
        return false;
    }
}

int auto_play(ClientState& state) {
    if (!state.got_round || state.current_level_text.empty()) {
        state.got_round = false;
        state.got_scored = false;
        state.got_round_end = false;
        prefix::net::Message start;
        start.type = "START";
        if (!send_message(state, start)) {
            return 1;
        }
        if (!pump_until(state, [](const ClientState& s) { return s.got_round; }, 5000)) {
            std::cerr << "[client] timed out waiting for ROUND\n";
            return 1;
        }
    }
    if (!submit_optimal_plan(state)) {
        return 1;
    }
    if (!pump_until(state, [](const ClientState& s) { return s.got_scored && s.got_round_end; }, 5000)) {
        if (state.got_scored) {
            std::cout << "[client] plan scored; waiting for other players to finish the round\n";
        } else {
            std::cerr << "[client] timed out waiting for SCORED/ROUND_END\n";
        }
        return 1;
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    std::string host = "127.0.0.1";
    std::uint64_t port = 5555;
    std::string name = "player";
    bool auto_mode = false;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            print_usage(argv[0]);
            return 0;
        }
        if (arg == "--host") {
            if (i + 1 >= argc) {
                std::cerr << "error: --host requires a value\n";
                return 2;
            }
            host = argv[++i];
        } else if (arg == "--port") {
            if (i + 1 >= argc || !parse_u64(argv[++i], port) || port > 65535) {
                std::cerr << "error: --port requires an integer in [0, 65535]\n";
                return 2;
            }
        } else if (arg == "--name") {
            if (i + 1 >= argc) {
                std::cerr << "error: --name requires a value\n";
                return 2;
            }
            name = argv[++i];
        } else if (arg == "--auto") {
            auto_mode = true;
        } else {
            std::cerr << "error: unknown option " << arg << "\n";
            print_usage(argv[0]);
            return 2;
        }
    }

    ClientState state;
    state.name = name;
    std::string error;
    if (!state.socket.connect(host, static_cast<std::uint16_t>(port), &error)) {
        std::cerr << "error: cannot connect to " << host << ":" << port << ": " << error << "\n";
        return 1;
    }
    std::cout << "Connected to " << host << ":" << port << " as " << name << "\n";

    prefix::net::Message hello;
    hello.type = "HELLO";
    hello.fields["name"] = name;
    if (!send_message(state, hello)) {
        std::cerr << "error: failed to send HELLO\n";
        return 1;
    }
    if (!pump_until(state, [](const ClientState& s) { return s.got_welcome; }, 3000)) {
        std::cerr << "error: timed out waiting for WELCOME\n";
        return 1;
    }
    if (state.got_round && !state.current_level_text.empty()) {
        std::cout << "[client] a round is already in progress; ROUND received\n";
    }

    if (auto_mode) {
        const int result = auto_play(state);
        return result;
    }

    std::cout << "Commands: start | auto | submit <subnet>=<cidr> ... | heartbeat | replay | quit\n";
    int heartbeat_seq = 0;
    std::string line;
    while (!state.closed) {
        std::cout << "arena> " << std::flush;
        if (!std::getline(std::cin, line)) {
            break;
        }
        std::istringstream input(line);
        std::string command;
        input >> command;
        if (command.empty()) {
            continue;
        }
        if (command == "start") {
            prefix::net::Message message;
            message.type = "START";
            if (send_message(state, message)) {
                pump_for(state, 300);
            }
        } else if (command == "auto") {
            if (submit_optimal_plan(state)) {
                pump_for(state, 500);
            }
        } else if (command == "submit") {
            prefix::net::Message message;
            message.type = "SUBMIT";
            std::string token;
            bool ok = true;
            bool any = false;
            while (input >> token) {
                const std::size_t equals = token.find('=');
                if (equals == std::string::npos || equals == 0) {
                    ok = false;
                    break;
                }
                message.fields[token.substr(0, equals)] = token.substr(equals + 1);
                any = true;
            }
            if (!ok || !any) {
                std::cout << "usage: submit <subnet>=<cidr> ...\n";
                continue;
            }
            if (send_message(state, message)) {
                pump_for(state, 400);
            }
        } else if (command == "heartbeat") {
            prefix::net::Message message;
            message.type = "HEARTBEAT";
            message.fields["seq"] = std::to_string(++heartbeat_seq);
            if (send_message(state, message)) {
                pump_for(state, 200);
            }
        } else if (command == "replay") {
            prefix::net::Message message;
            message.type = "REPLAY";
            if (send_message(state, message)) {
                pump_for(state, 300);
            }
        } else if (command == "help") {
            std::cout << "Commands: start | auto | submit <subnet>=<cidr> ... | heartbeat | replay | quit\n";
        } else if (command == "quit" || command == "exit") {
            break;
        } else {
            std::cout << "unknown command: " << command << " (type help)\n";
        }
    }
    return 0;
}
