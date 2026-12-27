#pragma once

#include "prefix/level.hpp"
#include "prefix/net_protocol.hpp"
#include "prefix/tcp_socket.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace prefix::net {

struct ArenaConfig {
    std::string level_text; // empty => default_level_text()
    std::uint16_t port = 0; // 0 => ephemeral port
    int heartbeat_timeout_ms = 5000;
    std::uint64_t seed = 0xA11CE;
};

// Authoritative, room-based challenge/leaderboard server for task 01.
//
// Protocol (length-prefixed text frames, see net_protocol.hpp):
//   C->S HELLO      name=<name> [token=<session token>]
//   S->C WELCOME    id=<n> name=<name> token=<token> round=<n> phase=<waiting|playing>
//   C->S START
//   S->C ROUND      round=<n> level_name=<name> level=<escaped level text>
//   C->S SUBMIT     <subnet>=<cidr> ...            (one field per subnet)
//   S->C SCORED     round=<n> valid=<0|1> score=<0-100> stars=<0-3> errors=<text>
//   S->C ROUND_END  round=<n> winner=<name|draw> leaderboard=<name:score:stars;...>
//   C->S HEARTBEAT  seq=<n>
//   S->C HEARTBEAT_ACK seq=<n>
//   C->S REPLAY
//   S->C REPLAY     data=<text>
//   S->C ERROR      code=<code> detail=<text>
//
// The server owns scoring: clients only send plans, never scores. Sessions
// survive disconnect via the token returned in WELCOME.
class ArenaServer {
public:
    explicit ArenaServer(ArenaConfig config);
    ~ArenaServer();

    ArenaServer(const ArenaServer&) = delete;
    ArenaServer& operator=(const ArenaServer&) = delete;

    bool start(std::string* error = nullptr);
    void stop();

    [[nodiscard]] std::uint16_t port() const noexcept { return listener_.local_port(); }
    [[nodiscard]] bool running() const noexcept { return running_.load(); }
    [[nodiscard]] std::string replay_text() const;

private:
    struct Connection {
        int id = -1;
        TcpSocket socket;
        int player_id = -1;
        std::mutex send_mutex;
        std::thread thread;
    };

    struct Player {
        int id = -1;
        std::string name;
        std::string token;
        bool connected = false;
        int connection_id = -1;
        std::chrono::steady_clock::time_point last_seen;
        bool submitted = false;
        int best_score = -1;
        int last_score = 0;
        int last_stars = 0;
        std::string last_plan;
    };

    void accept_loop();
    void handle_connection(const std::shared_ptr<Connection>& connection);
    void handle_message(const std::shared_ptr<Connection>& connection, const Message& message);
    void handle_hello(const std::shared_ptr<Connection>& connection, const Message& message);
    void handle_start(const std::shared_ptr<Connection>& connection);
    void handle_submit(const std::shared_ptr<Connection>& connection, const Message& message);
    void handle_heartbeat(const std::shared_ptr<Connection>& connection, const Message& message);
    void handle_replay(const std::shared_ptr<Connection>& connection);
    void on_disconnect(const std::shared_ptr<Connection>& connection);
    void check_heartbeats();

    void send_message(const std::shared_ptr<Connection>& connection, const Message& message);
    void send_error(const std::shared_ptr<Connection>& connection, const std::string& code,
                    const std::string& detail);
    void broadcast(const Message& message, const std::vector<std::shared_ptr<Connection>>& connections);

    [[nodiscard]] Player* find_connection_player_locked(const std::shared_ptr<Connection>& connection);
    [[nodiscard]] std::vector<std::shared_ptr<Connection>> connected_connections_locked() const;
    std::string make_token_locked();
    static std::string sanitize_name(const std::string& raw);

    ArenaConfig config_;
    Level level_;
    TcpSocket listener_;
    std::atomic<bool> running_{false};
    std::thread accept_thread_;

    mutable std::mutex mutex_;
    std::map<int, Player> players_;
    std::unordered_map<int, std::shared_ptr<Connection>> connections_;
    std::vector<std::string> replay_;
    std::mt19937_64 rng_;
    int next_player_id_ = 1;
    int next_connection_id_ = 1;
    int round_ = 0;
    bool round_active_ = false;
};

} // namespace prefix::net
