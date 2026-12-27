#include "prefix/i18n.hpp"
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

using prefix::tr;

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
    std::cout << tr("Usage: ", "用法：") << program << tr(" [options]\n", " [选项]\n")
              << "\n"
              << tr("Options:\n", "选项：\n")
              << tr("  --lang <en|zh>     output language (default: system UI language)\n",
                    "  --lang <en|zh>     输出语言（默认跟随系统界面语言）\n")
              << tr("  --host <addr>      server host (default 127.0.0.1)\n",
                    "  --host <地址>      服务端地址（默认 127.0.0.1）\n")
              << tr("  --port <N>         server port (default 5555)\n", "  --port <N>         服务端端口（默认 5555）\n")
              << tr("  --name <name>      player name (default player)\n", "  --name <名字>      玩家名字（默认 player）\n")
              << tr("  --password <pw>    password for servers with authentication\n",
                    "  --password <密码>  认证模式服务端的密码\n")
              << tr("  --room <id>        join this room id in HELLO (default: lobby)\n",
                    "  --room <id>        登录时加入指定房间（默认进入大厅）\n")
              << tr("  --tls              connect using TLS 1.2 (requires server --tls)\n",
                    "  --tls              使用 TLS 1.2 连接（服务端需开启 --tls）\n")
              << tr("  --cacert <file>    server certificate (PEM) to pin when using TLS\n",
                    "  --cacert <文件>    使用 TLS 时要固定的服务器证书（PEM）\n")
              << tr("  --insecure         with --tls: skip certificate pinning (demo only)\n",
                    "  --insecure         配合 --tls：跳过证书校验（仅演示用）\n")
              << tr("  --auto             connect, start/join a round, solve optimally, submit and exit\n",
                    "  --auto             连接后自动开始/加入回合、求解、提交并退出\n")
              << tr("  --help             show this help\n", "  --help             显示本帮助\n");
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
        std::cerr << tr("[client] encode error: ", "[客户端] 编码错误：") << e.what() << "\n";
        return false;
    }
}

void print_client_guide(const ClientState& state) {
    std::cout << "\n" << tr("================ QUICK GUIDE ================\n",
                            "================ 快速指南 ================\n");
    if (!state.current_level_text.empty()) {
        std::cout << tr("A round is already running in your room.\n",
                        "你所在的房间正在回合中。\n")
                  << tr("  1) Type 'auto' to solve the level and submit an optimal plan.\n",
                        "  1) 输入 auto：本地求解并提交最优方案。\n")
                  << tr("  2) Or type 'showlevel' to see the subnets, then 'submit <subnet>=<cidr> ...'.\n",
                        "  2) 或者输入 showlevel 看子网，再输入 submit 子网=前缀 ... 手动提交。\n")
                  << tr("  3) Wait for [server] SCORED and [server] ROUND_END.\n",
                        "  3) 等待服务端返回 SCORED（评分）和 ROUND_END（回合结束）。\n");
    } else {
        std::cout << tr("1) Type 'rooms' to see rooms (default room 1 = lobby).\n",
                        "1) 输入 rooms 查看房间列表（默认房间 1 = lobby 大厅）。\n")
                  << tr("2) Optional: one player types 'create office'; others type 'join 2' (use the id from ROOM_LIST).\n",
                        "2) 可选：一名玩家输入 create office；其他人输入 join 2（房间号以 ROOM_LIST 为准）。\n")
                  << tr("3) One player types 'start'; everyone in that room receives [server] ROUND.\n",
                        "3) 任意一名玩家输入 start；同房间的所有人会收到 ROUND。\n")
                  << tr("4) Each player types 'auto' to solve and submit (or 'showlevel' then 'submit hq=... branch-a=...').\n",
                        "4) 每个人输入 auto 自动求解并提交（也可以 showlevel 后手动 submit 子网=前缀 ...）。\n")
                  << tr("5) After [server] SCORED / [server] ROUND_END: 'replay' shows submissions, 'start' plays another round.\n",
                        "5) 看到 SCORED / ROUND_END 后：replay 看提交记录，start 再来一回合。\n");
    }
    std::cout << tr("Commands: rooms | create <name> | join <id> | leave | start | auto | showlevel | submit | heartbeat | replay | language [en|zh] | help | quit\n",
                    "命令：rooms 房间列表 | create 房间名 | join 房间号 | leave 离开 | start 开始 | auto 自动求解提交 | showlevel 看关卡 | submit 手动提交 | heartbeat 心跳 | replay 重放 | language [en|zh] 切换语言 | help 帮助 | quit 退出\n")
              << tr("Type 'language' to toggle English/Chinese at any time.\n",
                    "随时输入 language 可在中英文之间切换。\n")
              << "=============================================\n\n";
}

void switch_language_interactive(const std::string& value) {
    if (value.empty()) {
        prefix::set_language(prefix::language() == prefix::Language::Chinese ? prefix::Language::English
                                                                               : prefix::Language::Chinese);
    } else {
        prefix::Language parsed = prefix::Language::English;
        if (!prefix::parse_language(value, parsed)) {
            std::cout << tr("usage: language [en|zh] (no argument toggles the language)\n",
                            "用法：language [en|zh]（不带参数则在中英文之间切换）\n");
            return;
        }
        prefix::set_language(parsed);
    }
    std::cout << tr("Language switched to English. Type 'guide' to see commands in English.\n",
                    "语言已切换为中文。输入 guide 查看中文快速指南。\n");
}

void handle_server_message(ClientState& state, const prefix::net::Message& message) {
    std::cout << "[server] " << message.type;
    for (const auto& entry : message.fields) {
        if (entry.first == "level") {
            std::cout << " level=<" << entry.second.size() << tr(" chars>", " 字符>");
        } else if (entry.first == "data") {
            std::cout << " data=<" << entry.second.size() << tr(" chars>", " 字符>");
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
        std::cout << tr("[client] You are ", "[客户端] 你是 ") << state.name << tr(" (id=", "（id=") << state.id
                  << tr(") in room ", "），当前房间 ") << state.current_room << " ("
                  << state.current_room_name << tr(").\n", "）。\n");
    } else if (message.type == "ROOM_JOINED") {
        state.current_room = parse_int(message.get("room"), 0);
        state.current_room_name = message.get("name");
        std::cout << tr("[client] Now in room ", "[客户端] 已进入房间 ") << state.current_room << " ("
                  << state.current_room_name << "). ";
        if (message.get("phase") == "waiting") {
            std::cout << tr("Type 'start' to begin a round.\n", "输入 start 开始一回合。\n");
        } else {
            std::cout << tr("A round is running here; type 'auto' to solve and submit.\n",
                            "这个房间正在回合中，输入 auto 自动求解并提交。\n");
        }
    } else if (message.type == "LEFT_ROOM") {
        state.current_room = 0;
        state.current_room_name.clear();
        std::cout << tr("[client] You left the room. Use 'rooms' + 'join <id>' or 'create <name>' to enter another room.\n",
                        "[客户端] 你已离开房间。输入 rooms 再用 join 房间号 或 create 房间名 进入其他房间。\n");
    } else if (message.type == "ROUND") {
        state.got_round = true;
        state.got_scored = false;
        state.got_round_end = false;
        state.current_round = parse_int(message.get("round"), 0);
        state.current_level_text = message.get("level");
        try {
            const prefix::Level level = prefix::parse_level(state.current_level_text);
            std::cout << tr("[client] Level ", "[客户端] 关卡 ") << level.name << tr(": base ", "：基地址块 ")
                      << prefix::format_prefix(level.base_block) << tr("; subnets:", "；子网：");
            for (const prefix::SubnetRequest& request : level.requests) {
                std::cout << " " << request.name << "(" << request.required_hosts << tr(" hosts", " 台") << ")";
            }
            std::cout << "\n"
                      << tr("[client] Type 'auto' to solve and submit, 'showlevel' for the full level text,\n         or 'submit <subnet>=<cidr> ...' to do it by hand.\n",
                            "[客户端] 输入 auto 自动求解并提交；输入 showlevel 查看完整关卡文本；\n         也可以输入 submit 子网=前缀 ... 手动提交。\n");
        } catch (const std::exception&) {
            std::cout << tr("[client] Type 'auto' to solve and submit, or 'showlevel' for the level text.\n",
                            "[客户端] 输入 auto 自动求解并提交，输入 showlevel 查看关卡文本。\n");
        }
    } else if (message.type == "SCORED") {
        state.got_scored = true;
    } else if (message.type == "ROUND_END") {
        state.got_round_end = true;
        const std::string winner = message.get("winner");
        if (winner == state.name) {
            std::cout << tr("[client] You win this round!\n", "[客户端] 这一回合你赢了！\n");
        } else if (winner == "draw") {
            std::cout << tr("[client] This round is a draw.\n", "[客户端] 这一回合平局。\n");
        } else {
            std::cout << tr("[client] ", "[客户端] ") << winner << tr(" wins this round.\n", " 赢得这一回合。\n");
        }
        std::cout << tr("[client] Type 'start' for another round, 'rooms' for rooms, 'replay' to review, 'quit' to exit.\n",
                        "[客户端] 输入 start 再来一回合，rooms 看房间，replay 看提交记录，quit 退出。\n");
    } else if (message.type == "REPLAY") {
        std::cout << message.get("data") << "\n";
    } else if (message.type == "ERROR") {
        if (message.get("code") == "auth_failed") {
            state.auth_failed = true;
        }
    }
}

bool process_incoming(ClientState& state) {
    while (state.decoder.has_frame()) {
        const std::string payload = state.decoder.pop_frame();
        const std::optional<prefix::net::Message> message = prefix::net::decode_message(payload);
        if (!message.has_value()) {
            std::cerr << tr("[client] bad message from server\n", "[客户端] 收到无法解析的服务端消息\n");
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
            std::cout << tr("[client] no ROUND received (is another round active? try 'showlevel' or 'start')\n",
                            "[客户端] 没收到 ROUND（可能当前有回合正在进行？试试 showlevel 或 start）\n");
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
        std::cout << tr("[client] no round yet; type 'start' or 'auto' first\n",
                        "[客户端] 还没有回合；先输入 start 或 auto\n");
        return false;
    }
    try {
        const prefix::Level level = prefix::parse_level(state.current_level_text);
        const prefix::VlsmSolution solution = prefix::solve_vlsm(level);
        if (!solution.feasible) {
            std::cout << tr("[client] solver failed: ", "[客户端] 求解失败：") << solution.error << "\n";
            return false;
        }
        prefix::net::Message submit;
        submit.type = "SUBMIT";
        for (const prefix::SubnetAllocation& allocation : solution.allocations) {
            submit.fields[allocation.subnet] = prefix::format_prefix(allocation.prefix);
        }
        return send_message(state, submit);
    } catch (const std::exception& e) {
        std::cout << tr("[client] auto solve error: ", "[客户端] 自动求解出错：") << e.what() << "\n";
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
            std::cerr << tr("[client] timed out waiting for ROUND\n", "[客户端] 等待 ROUND 超时\n");
            return 1;
        }
    }
    if (!submit_optimal_plan(state)) {
        return 1;
    }
    if (!pump_until(state, [](const ClientState& s) { return s.got_scored && s.got_round_end; }, 5000)) {
        if (state.got_scored) {
            std::cout << tr("[client] plan scored; waiting for other players to finish the round\n",
                            "[客户端] 方案已评分，正在等其他玩家完成本回合\n");
        } else {
            std::cerr << tr("[client] timed out waiting for SCORED/ROUND_END\n",
                            "[客户端] 等待 SCORED/ROUND_END 超时\n");
        }
        return 1;
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    std::vector<std::string> args;
    try {
        args = prefix::initialize_language(argc, argv);
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 2;
    }
    prefix::setup_console_utf8();

    std::string host = "127.0.0.1";
    std::uint64_t port = 5555;
    std::string name = "player";
    std::string password;
    std::string cacert;
    std::optional<int> room;
    bool auto_mode = false;
    bool use_tls = false;
    bool insecure = false;

    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& arg = args[i];
        if (arg == "--help" || arg == "-h") {
            print_usage(argv[0]);
            return 0;
        }
        if (arg == "--host") {
            if (i + 1 >= args.size()) {
                std::cerr << tr("error: --host requires a value\n", "错误：--host 需要一个值\n");
                return 2;
            }
            host = args[++i];
        } else if (arg == "--port") {
            if (i + 1 >= args.size() || !parse_u64(args[++i], port) || port > 65535) {
                std::cerr << tr("error: --port requires an integer in [0, 65535]\n",
                                "错误：--port 需要 0 到 65535 的整数\n");
                return 2;
            }
        } else if (arg == "--name") {
            if (i + 1 >= args.size()) {
                std::cerr << tr("error: --name requires a value\n", "错误：--name 需要一个值\n");
                return 2;
            }
            name = args[++i];
        } else if (arg == "--password") {
            if (i + 1 >= args.size()) {
                std::cerr << tr("error: --password requires a value\n", "错误：--password 需要一个值\n");
                return 2;
            }
            password = args[++i];
        } else if (arg == "--room") {
            std::uint64_t value = 0;
            if (i + 1 >= args.size() || !parse_u64(args[++i], value) || value == 0 || value > 1000000) {
                std::cerr << tr("error: --room requires a positive integer\n", "错误：--room 需要一个正整数\n");
                return 2;
            }
            room = static_cast<int>(value);
        } else if (arg == "--tls") {
            use_tls = true;
        } else if (arg == "--cacert") {
            if (i + 1 >= args.size()) {
                std::cerr << tr("error: --cacert requires a file path\n", "错误：--cacert 需要一个文件路径\n");
                return 2;
            }
            cacert = args[++i];
        } else if (arg == "--insecure") {
            insecure = true;
        } else if (arg == "--auto") {
            auto_mode = true;
        } else {
            std::cerr << tr("error: unknown option ", "错误：未知选项 ") << arg << "\n";
            print_usage(argv[0]);
            return 2;
        }
    }

    prefix::net::TcpSocket raw_socket;
    std::string error;
    if (!raw_socket.connect(host, static_cast<std::uint16_t>(port), &error)) {
        std::cerr << tr("error: cannot connect to ", "错误：无法连接到 ") << host << ":" << port
                  << "：" << error << "\n";
        return 1;
    }

    ClientState state;
    state.name = name;
    if (use_tls) {
#ifdef PREFIX_HAS_TLS
        if (cacert.empty() && !insecure) {
            std::cerr << tr("error: TLS requires --cacert <server.crt> (or --insecure for a demo)\n",
                            "错误：使用 TLS 时需要 --cacert <server.crt>（或演示时用 --insecure）\n");
            return 2;
        }
        auto client_context = std::make_shared<prefix::net::TlsClientContext>(cacert, insecure, &error);
        if (client_context->impl() == nullptr) {
            std::cerr << tr("error: cannot initialize TLS client: ", "错误：TLS 客户端初始化失败：")
                      << error << "\n";
            return 1;
        }
        auto tls = std::make_unique<prefix::net::TlsTransport>(std::move(raw_socket), client_context, host);
        if (!tls->handshake(5000, &error)) {
            std::cerr << tr("error: TLS handshake failed: ", "错误：TLS 握手失败：") << error << "\n";
            return 1;
        }
        state.transport = std::move(tls);
        std::cout << tr("Connected to ", "已连接到 ") << host << ":" << port << tr(" as ", "，名字 ")
                  << name << tr(" (TLS)\n", "（TLS 加密）\n");
#else
        std::cerr << tr("error: TLS support not built (configure with PREFIX_ENABLE_TLS=ON on Windows)\n",
                        "错误：构建时未启用 TLS（Windows 上配置 PREFIX_ENABLE_TLS=ON）\n");
        return 1;
#endif
    } else {
        state.transport = std::make_unique<prefix::net::TcpTransport>(std::move(raw_socket));
        std::cout << tr("Connected to ", "已连接到 ") << host << ":" << port << tr(" as ", "，名字 ")
                  << name << tr(" (plain TCP)\n", "（明文 TCP）\n");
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
        std::cerr << tr("error: failed to send HELLO\n", "错误：发送 HELLO 失败\n");
        return 1;
    }
    if (!pump_until(state,
                    [](const ClientState& s) { return s.got_welcome || s.auth_failed || s.closed; },
                    4000)) {
        std::cerr << tr("error: timed out waiting for WELCOME\n", "错误：等待 WELCOME 超时\n");
        return 1;
    }
    if (!state.got_welcome) {
        std::cerr << tr("error: server rejected HELLO (authentication failed)\n",
                        "错误：服务端拒绝了 HELLO（认证失败）\n");
        return 1;
    }
    if (state.got_round && !state.current_level_text.empty()) {
        std::cout << tr("[client] a round is already in progress; ROUND received\n",
                        "[客户端] 当前回合正在进行中，已收到 ROUND\n");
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
        } else if (command == "language" || command == "lang") {
            std::string language_value;
            input >> language_value;
            switch_language_interactive(language_value);
        } else if (command == "showlevel" || command == "level") {
            if (state.current_level_text.empty()) {
                std::cout << tr("no round yet; type 'start' or 'auto' first\n",
                                "还没有回合；先输入 start 或 auto\n");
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
                std::cout << tr("usage: submit <subnet>=<cidr> ...\n", "用法：submit 子网=前缀 ...\n");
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
                std::cout << tr("usage: create <name>\n", "用法：create 房间名\n");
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
                std::cout << tr("usage: join <room-id>\n", "用法：join 房间号\n");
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
            print_client_guide(state);
        } else if (command == "quit" || command == "exit") {
            break;
        } else {
            std::cout << tr("unknown command: ", "未知命令：") << command
                      << tr(" (type help)\n", "（输入 help 查看帮助）\n");
        }
    }
    return 0;
}
