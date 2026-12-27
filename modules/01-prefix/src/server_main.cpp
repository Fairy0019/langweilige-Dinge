#include "prefix/arena_server.hpp"
#include "prefix/auth.hpp"
#include "prefix/i18n.hpp"
#include "prefix/level.hpp"

#include <chrono>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

using prefix::tr;

void print_usage(const char* program) {
    std::cout << tr("Usage: ", "用法：") << program << tr(" [options]\n", " [选项]\n")
              << "\n"
              << tr("Options:\n", "选项：\n")
              << tr("  --lang <en|zh>             output language (default: system UI language)\n",
                    "  --lang <en|zh>             输出语言（默认跟随系统界面语言）\n")
              << tr("  --port <N>                 TCP port (default 5555; 0 = ephemeral)\n",
                    "  --port <N>                 TCP 端口（默认 5555，0 表示自动分配）\n")
              << tr("  --level <file>             VLSM level file (default: built-in vlsm-101)\n",
                    "  --level <文件>             VLSM 关卡文件（默认使用内置 vlsm-101）\n")
              << tr("  --heartbeat-timeout <ms>   drop idle sessions after this timeout (default 5000)\n",
                    "  --heartbeat-timeout <ms>   超过该时间没心跳就判定离线（默认 5000）\n")
              << tr("  --round-timeout <ms>       auto-finish a round after this time (default 60000; 0 = off)\n",
                    "  --round-timeout <ms>       回合超时时间，到期自动结算（默认 60000，0 关闭）\n")
              << tr("  --max-room-players <N>     capacity per room (default 16)\n",
                    "  --max-room-players <N>     每个房间人数上限（默认 16）\n")
              << tr("  --users <file>             users file (name:salt:hash:iterations); enables authentication\n",
                    "  --users <文件>             用户文件（name:salt:hash:iterations），启用密码认证\n")
              << tr("  --tls                      wrap connections in TLS 1.2 (Windows SChannel)\n",
                    "  --tls                      使用 TLS 1.2 加密连接（Windows SChannel）\n")
              << tr("  --cert <file.pfx>          server certificate PFX for --tls\n",
                    "  --cert <文件.pfx>          --tls 使用的服务器证书 PFX\n")
              << tr("  --cert-password <pw>       password for the PFX file\n",
                    "  --cert-password <口令>     PFX 证书口令\n")
              << tr("  --seed <N>                 kept for compatibility; tokens use secure random\n",
                    "  --seed <N>                 兼容保留；会话令牌使用安全随机数\n")
              << tr("  --help                     show this help\n", "  --help                     显示本帮助\n");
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
    std::vector<std::string> args;
    try {
        args = prefix::initialize_language(argc, argv);
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 2;
    }
    prefix::setup_console_utf8();

    prefix::net::ArenaConfig config;
    config.port = 5555;
    std::string users_path;

    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& arg = args[i];
        if (arg == "--help" || arg == "-h") {
            print_usage(argv[0]);
            return 0;
        }
        if (arg == "--port") {
            std::uint64_t value = 0;
            if (i + 1 >= args.size() || !parse_u64(args[++i], value) || value > 65535) {
                std::cerr << tr("error: --port requires an integer in [0, 65535]\n",
                                "错误：--port 需要 0 到 65535 的整数\n");
                return 2;
            }
            config.port = static_cast<std::uint16_t>(value);
        } else if (arg == "--level") {
            if (i + 1 >= args.size()) {
                std::cerr << tr("error: --level requires a file path\n", "错误：--level 需要一个文件路径\n");
                return 2;
            }
            const std::string path = args[++i];
            if (!read_file(path, config.level_text)) {
                std::cerr << tr("error: cannot read level file: ", "错误：无法读取关卡文件：") << path << "\n";
                return 1;
            }
        } else if (arg == "--heartbeat-timeout") {
            std::uint64_t value = 0;
            if (i + 1 >= args.size() || !parse_u64(args[++i], value) || value == 0) {
                std::cerr << tr("error: --heartbeat-timeout requires a positive integer\n",
                                "错误：--heartbeat-timeout 需要一个正整数\n");
                return 2;
            }
            config.heartbeat_timeout_ms = static_cast<int>(value);
        } else if (arg == "--round-timeout") {
            std::uint64_t value = 0;
            if (i + 1 >= args.size() || !parse_u64(args[++i], value) || value > 3600000) {
                std::cerr << tr("error: --round-timeout requires an integer in [0, 3600000]\n",
                                "错误：--round-timeout 需要 0 到 3600000 的整数\n");
                return 2;
            }
            config.round_timeout_ms = static_cast<int>(value);
        } else if (arg == "--max-room-players") {
            std::uint64_t value = 0;
            if (i + 1 >= args.size() || !parse_u64(args[++i], value) || value == 0 || value > 1000) {
                std::cerr << tr("error: --max-room-players requires an integer in [1, 1000]\n",
                                "错误：--max-room-players 需要 1 到 1000 的整数\n");
                return 2;
            }
            config.max_room_players = static_cast<std::size_t>(value);
        } else if (arg == "--users") {
            if (i + 1 >= args.size()) {
                std::cerr << tr("error: --users requires a file path\n", "错误：--users 需要一个文件路径\n");
                return 2;
            }
            users_path = args[++i];
        } else if (arg == "--tls") {
            config.tls = true;
        } else if (arg == "--cert") {
            if (i + 1 >= args.size()) {
                std::cerr << tr("error: --cert requires a PFX file path\n", "错误：--cert 需要一个 PFX 文件路径\n");
                return 2;
            }
            config.tls_cert_file = args[++i];
        } else if (arg == "--cert-password") {
            if (i + 1 >= args.size()) {
                std::cerr << tr("error: --cert-password requires a value\n", "错误：--cert-password 需要一个值\n");
                return 2;
            }
            config.tls_cert_password = args[++i];
        } else if (arg == "--seed") {
            if (i + 1 >= args.size() || !parse_u64(args[++i], config.seed)) {
                std::cerr << tr("error: --seed requires a non-negative integer\n",
                                "错误：--seed 需要一个非负整数\n");
                return 2;
            }
        } else {
            std::cerr << tr("error: unknown option ", "错误：未知选项 ") << arg << "\n";
            print_usage(argv[0]);
            return 2;
        }
    }

    if (config.tls && (config.tls_cert_file.empty() || config.tls_cert_password.empty())) {
        std::cerr << tr("error: --tls requires --cert <server.pfx> and --cert-password <pw>\n",
                        "错误：--tls 需要同时提供 --cert <server.pfx> 和 --cert-password <口令>\n");
        return 2;
    }
    if (!users_path.empty()) {
        std::string users_error;
        if (!prefix::load_users_file(users_path, config.users, &users_error)) {
            std::cerr << tr("error: ", "错误：") << users_error << "\n";
            return 1;
        }
    }

    try {
        prefix::net::ArenaServer server(config);
        std::string error;
        if (!server.start(&error)) {
            std::cerr << tr("error: ", "错误：") << error << "\n";
            return 1;
        }
        const std::string level_name =
            config.level_text.empty() ? std::string("vlsm-101") : prefix::parse_level(config.level_text).name;
        std::cout << tr("Prefix Arena authoritative server\n", "Prefix Arena 权威服务端\n")
                  << tr("Listening on ", "监听地址：") << "0.0.0.0:" << server.port()
                  << tr(" (level: ", "（关卡：") << level_name << "）\n"
                  << tr("Transport: ", "传输方式：") << (config.tls ? "TLS 1.2 (SChannel)" : "plain TCP")
                  << tr(" | auth: ", " | 认证：")
                  << (config.users.empty() ? tr("open", "开放模式") : tr("password (PBKDF2)", "密码（PBKDF2）"))
                  << tr(" | round timeout: ", " | 回合超时：") << config.round_timeout_ms
                  << tr(" ms | heartbeat timeout: ", " ms | 心跳超时：") << config.heartbeat_timeout_ms << " ms\n"
                  << tr("Protocol: 4-byte big-endian length + text payload\n",
                        "协议：4 字节大端长度前缀 + 文本 payload\n")
                  << tr("Connect with: prefix_client --host 127.0.0.1 --port ", "连接命令：prefix_client --host 127.0.0.1 --port ")
                  << server.port() << tr(" --name alice\n", " --name alice\n")
                  << tr("Press Ctrl+C to stop.\n", "按 Ctrl+C 停止服务端。\n");
        std::cout.flush();
        for (;;) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
    } catch (const std::exception& e) {
        std::cerr << tr("error: ", "错误：") << e.what() << "\n";
        return 1;
    }
}
