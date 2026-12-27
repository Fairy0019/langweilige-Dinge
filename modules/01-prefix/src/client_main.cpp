#include "prefix/level.hpp"
#include "prefix/net_protocol.hpp"
#include "prefix/tcp_socket.hpp"
#include "prefix/tls_socket.hpp"
#include "prefix/transport.hpp"
#include "prefix/vlsm.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

struct ClientState {
    std::unique_ptr<prefix::net::Transport> transport;
    prefix::net::FrameDecoder decoder;
    std::string name;
    std::string token;
    int id = -1;
    int current_round = 0;
    int current_room = 0;
    std::string current_room_name;
    std::string current_level_text;
    bool got_welcome = false;
    bool auth_failed = false;
    bool got_round = false;
    bool got_scored = false;
    bool got_round_end = false;
    bool closed = false;
};

void print_usage(const char* program) {
    std::cout << "Usage: " << program << " [options]\n"
              << "\n"
              << "Options:\n"
              << "  --host <addr>      server host (default 127.0.0.1)\n"
              << "  --port <N>         server port (default 5555)\n"
              << "  --name <name>      player name (default player)\n"
              << "  --password <pw>    password for servers with authentication\n"
              << "  --room <id>        join this room id in HELLO (default: lobby)\n"
              << "  --tls              connect using TLS 1.2 (requires server --tls)\n"
              << "  --cacert <file>    server certificate (PEM) to pin when using TLS\n"
              << "  --insecure         with --tls: skip certificate pinning (demo only)\n"
              << "  --auto             connect, start/join a round, solve optimally, submit and exit\n"
              << "  --help             show this help\n";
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
        return state.transport && state.transport->send_all(frame.data(), frame.size());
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
        state.current_room = parse_int(message.get("room"), 0);
        state.current_room_name = message.get("room_name");
        std::cout << "[client] You are " << state.name << " (id=" << state.id << ") in room "
                  << state.current_room << " (" << state.current_room_name << ").\n";
    } else if (message.type == "ROOM_JOINED") {
        state.current_room = parse_int(message.get("room"), 0);
        state.current_room_name = message.get("name");
        std::cout << "[client] Now in room " << state.current_room << " (" << state.current_room_name
                  << "). ";
        if (message.get("phase") == "waiting") {
            std::cout << "Type 'start' to begin a round.\n";
        } else {
            std::cout << "A round is running here; type 'auto' to solve and submit.\n";
        }
    } else if (message.type == "LEFT_ROOM") {
        state.current_room = 0;
        state.current_room_name.clear();
        std::cout << "[client] You left the room. Use 'rooms' + 'join <id>' or 'create <name>' to enter another room.\n";
    } else if (message.type == "ROUND") {
        state.got_round = true;
        state.got_scored = false;
        state.got_round_end = false;
        state.current_round = parse_int(message.get("round"), 0);
        state.current_level_text = message.get("level");
        try {
            const prefix::Level level = prefix::parse_level(state.current_level_text);
            std::cout << "[client] Level " << level.name << ": base "
                      << prefix::format_prefix(level.base_block) << "; subnets:";
            for (const prefix::SubnetRequest& request : level.requests) {
                std::cout << " " << request.name << "(" << request.required_hosts << ")";
            }
            std::cout << "\n[client] Type 'auto' to solve and submit, 'showlevel' for the full level text,\n"
                      << "         or 'submit <subnet>=<cidr> ...' to do it by hand.\n";
        } catch (const std::exception&) {
            std::cout << "[client] Type 'auto' to solve and submit, or 'showlevel' for the level text.\n";
        }
    } else if (message.type == "SCORED") {
        state.got_scored = true;
    } else if (message.type == "ROUND_END") {
        state.got_round_end = true;
        const std::string winner = message.get("winner");
        if (winner == state.name) {
            std::cout << "[client] You win this round!\n";
        } else if (winner == "draw") {
            std::cout << "[client] This round is a draw.\n";
        } else {
            std::cout << "[client] " << winner << " wins this round.\n";
        }
        std::cout << "[client] Type 'start' for another round, 'rooms' for rooms, 'replay' to review, 'quit' to exit.\n";
    } else if (message.type == "REPLAY") {
        std::cout << message.get("data") << "\n";
    } else if (message.type == "ERROR") {
        if (message.get("code") == "auth_failed") {
            state.auth_failed = true;
        }
    }
}

void print_client_guide(const ClientState& state) {
    std::cout << "\n================ QUICK GUIDE ================\n";
    if (!state.current_level_text.empty()) {
        std::cout << "A round is already running in your room.\n"
                  << "  1) Type 'auto' to solve the level and submit an optimal plan.\n"
                  << "  2) Or type 'showlevel' to see the subnets, then 'submit <subnet>=<cidr> ...'.\n"
                  << "  3) Wait for [server] SCORED and [server] ROUND_END.\n";
    } else {
        std::cout << "1) Type 'rooms' to see rooms (default room 1 = lobby).\n"
                  << "2) Optional: one player types 'create office'; others type 'join 2' (use the id from ROOM_LIST).\n"
                  << "3) One player types 'start'; everyone in that room receives [server] ROUND.\n"
                  << "4) Each player types 'auto' to solve and submit (or 'showlevel' then 'submit hq=... branch-a=...').\n"
                  << "5) After [server] SCORED / [server] ROUND_END: 'replay' shows submissions, 'start' plays another round.\n";
    }
    std::cout << "Commands: rooms | create <name> | join <id> | leave | start | auto | showlevel | submit | heartbeat | replay | help | quit\n"
              << "=============================================\n\n";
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
        const int status = state.transport->recv_some(buffer, sizeof(buffer), wait_ms, received);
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
        const int status = state.transport->recv_some(buffer, sizeof(buffer), wait_ms, received);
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

bool submit_optimal_plan(ClientState& state);

bool interactive_auto(ClientState& state) {
    if (state.current_level_text.empty() || !state.got_round) {
        state.got_round = false;
        state.got_scored = false;
        state.got_round_end = false;
        prefix::net::Message start;
        start.type = "START";
        if (!send_message(state, start)) {
            return false;
        }
        if (!pump_until(state, [](const ClientState& s) { return s.got_round || s.closed; }, 2500)) {
            std::cout << "[client] no ROUND received (is another round active? try 'showlevel' or 'start')\n";
            return false;
        }
        if (!state.got_round) {
            return false;
        }
    }
    return submit_optimal_plan(state);
}

bool submit_optimal_plan(ClientState& state) {
    if (state.current_level_text.empty()) {
        std::cout << "[client] no round yet; type 'start' or 'auto' first\n";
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
    std::string password;
    std::string cacert;
    std::optional<int> room;
    bool auto_mode = false;
    bool use_tls = false;
    bool insecure = false;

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
        } else if (arg == "--password") {
            if (i + 1 >= argc) {
                std::cerr << "error: --password requires a value\n";
                return 2;
            }
            password = argv[++i];
        } else if (arg == "--room") {
            std::uint64_t value = 0;
            if (i + 1 >= argc || !parse_u64(argv[++i], value) || value == 0 || value > 1000000) {
                std::cerr << "error: --room requires a positive integer\n";
                return 2;
            }
            room = static_cast<int>(value);
        } else if (arg == "--tls") {
            use_tls = true;
        } else if (arg == "--cacert") {
            if (i + 1 >= argc) {
                std::cerr << "error: --cacert requires a file path\n";
                return 2;
            }
            cacert = argv[++i];
        } else if (arg == "--insecure") {
            insecure = true;
        } else if (arg == "--auto") {
            auto_mode = true;
        } else {
            std::cerr << "error: unknown option " << arg << "\n";
            print_usage(argv[0]);
            return 2;
        }
    }

    prefix::net::TcpSocket raw_socket;
    std::string error;
    if (!raw_socket.connect(host, static_cast<std::uint16_t>(port), &error)) {
        std::cerr << "error: cannot connect to " << host << ":" << port << ": " << error << "\n";
        return 1;
    }

    ClientState state;
    state.name = name;
    if (use_tls) {
#ifdef PREFIX_HAS_TLS
        if (cacert.empty() && !insecure) {
            std::cerr << "error: TLS requires --cacert <server.crt> (or --insecure for a demo)\n";
            return 2;
        }
        auto client_context = std::make_shared<prefix::net::TlsClientContext>(cacert, insecure, &error);
        if (client_context->impl() == nullptr) {
            std::cerr << "error: cannot initialize TLS client: " << error << "\n";
            return 1;
        }
        auto tls = std::make_unique<prefix::net::TlsTransport>(std::move(raw_socket), client_context, host);
        if (!tls->handshake(5000, &error)) {
            std::cerr << "error: TLS handshake failed: " << error << "\n";
            return 1;
        }
        state.transport = std::move(tls);
        std::cout << "Connected to " << host << ":" << port << " as " << name << " (TLS)\n";
#else
        std::cerr << "error: TLS support not built (configure with PREFIX_ENABLE_TLS=ON on Windows)\n";
        return 1;
#endif
    } else {
        state.transport = std::make_unique<prefix::net::TcpTransport>(std::move(raw_socket));
        std::cout << "Connected to " << host << ":" << port << " as " << name << "\n";
    }

    prefix::net::Message hello;
    hello.type = "HELLO";
    hello.fields["name"] = name;
    if (!password.empty()) {
        hello.fields["password"] = password;
    }
    if (room.has_value()) {
        hello.fields["room"] = std::to_string(*room);
    }
    if (!send_message(state, hello)) {
        std::cerr << "error: failed to send HELLO\n";
        return 1;
    }
    if (!pump_until(state,
                    [](const ClientState& s) { return s.got_welcome || s.auth_failed || s.closed; },
                    4000)) {
        std::cerr << "error: timed out waiting for WELCOME\n";
        return 1;
    }
    if (!state.got_welcome) {
        std::cerr << "error: server rejected HELLO (authentication failed)\n";
        return 1;
    }
    if (state.got_round && !state.current_level_text.empty()) {
        std::cout << "[client] a round is already in progress; ROUND received\n";
    }

    if (auto_mode) {
        return auto_play(state);
    }

    print_client_guide(state);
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
            if (interactive_auto(state)) {
                pump_for(state, 500);
            }
        } else if (command == "guide" || command == "tutorial") {
            print_client_guide(state);
        } else if (command == "showlevel" || command == "level") {
            if (state.current_level_text.empty()) {
                std::cout << "no round yet; type 'start' or 'auto' first\n";
            } else {
                std::cout << state.current_level_text;
                if (state.current_level_text.empty() || state.current_level_text.back() != '\n') {
                    std::cout << "\n";
                }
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
        } else if (command == "rooms") {
            prefix::net::Message message;
            message.type = "ROOMS";
            if (send_message(state, message)) {
                pump_for(state, 300);
            }
        } else if (command == "create") {
            std::string room_name;
            input >> room_name;
            if (room_name.empty()) {
                std::cout << "usage: create <name>\n";
                continue;
            }
            prefix::net::Message message;
            message.type = "CREATE_ROOM";
            message.fields["name"] = room_name;
            if (send_message(state, message)) {
                pump_for(state, 300);
            }
        } else if (command == "join") {
            std::string room_id;
            input >> room_id;
            if (room_id.empty()) {
                std::cout << "usage: join <room-id>\n";
                continue;
            }
            prefix::net::Message message;
            message.type = "JOIN_ROOM";
            message.fields["room"] = room_id;
            if (send_message(state, message)) {
                pump_for(state, 300);
            }
        } else if (command == "leave") {
            prefix::net::Message message;
            message.type = "LEAVE_ROOM";
            if (send_message(state, message)) {
                pump_for(state, 300);
            }
        } else if (command == "help") {
            std::cout << "Commands: rooms | create <name> | join <id> | leave | start | auto | showlevel | submit <subnet>=<cidr> ... | heartbeat | replay | guide | quit\n"
                      << "Typical flow: one player 'start' -> everyone 'auto' -> read SCORED / ROUND_END -> 'replay'.\n";
        } else if (command == "quit" || command == "exit") {
            break;
        } else {
            std::cout << "unknown command: " << command << " (type help)\n";
        }
    }
    return 0;
}
