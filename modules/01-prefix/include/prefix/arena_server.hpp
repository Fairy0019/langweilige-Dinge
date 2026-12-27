#pragma once

#include "prefix/auth.hpp"
#include "prefix/level.hpp"
#include "prefix/net_protocol.hpp"
#include "prefix/tcp_socket.hpp"
#include "prefix/tls_socket.hpp"
#include "prefix/transport.hpp"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace prefix::net {

struct ArenaConfig {
    std::string level_text; // empty => default_level_text()
    std::uint16_t port = 0; // 0 => ephemeral port
    int heartbeat_timeout_ms = 5000;
    int round_timeout_ms = 60000; // <= 0 disables the round timer
    std::uint64_t seed = 0xA11CE; // kept for API compatibility (tokens use secure random)
    UserStore users;              // empty => open mode (name only, token reconnect)
    bool tls = false;             // wrap every connection in TLS (SChannel) when built
    std::string tls_cert_file;    // PFX file for server TLS
    std::string tls_cert_password;
    std::size_t max_room_players = 16;
};

// Authoritative, room-based challenge/leaderboard server for task 01.
//
// Protocol (length-prefixed text frames, see net_protocol.hpp):
//   C->S HELLO        name=<name> [password=<pw>] [token=<session token>] [room=<id>]
//   S->C WELCOME      id=<n> name=<name> token=<token> round=<n> phase=<waiting|playing>
//                     room=<id> room_name=<name> players=<connected in room>
//   C->S ROOMS
//   S->C ROOM_LIST    rooms=<id:name:connected:phase;...> count=<n>
//   C->S CREATE_ROOM  name=<name>
//   C->S JOIN_ROOM    room=<id>
//   C->S LEAVE_ROOM
//   S->C ROOM_JOINED  room=<id> name=<name> phase=<waiting|playing>
//   S->C LEFT_ROOM    room=<old id>
//   C->S START
//   S->C ROUND        round=<n> level_name=<name> level=<escaped level text> timeout_ms=<ms>
//   C->S SUBMIT       <subnet>=<cidr> ...
//   S->C SCORED       round=<n> valid=<0|1> score=<0-100> stars=<0-3> errors=<text>
//   S->C ROUND_END    round=<n> winner=<name|draw> leaderboard=<name:score:stars;...> reason=<all_submitted|timeout>
//   C->S HEARTBEAT    seq=<n>
//   S->C HEARTBEAT_ACK seq=<n>
//   C->S REPLAY
//   S->C REPLAY       data=<text>
//   S->C ERROR        code=<code> detail=<text>
//
// The server owns scoring: clients only send plans, never scores. Sessions
// survive disconnect via the token returned in WELCOME. When ArenaConfig::users
// is non-empty, HELLO requires a valid password or session token.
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
        std::unique_ptr<Transport> transport;
        int player_id = -1;
        std::mutex send_mutex;
        std::thread thread;
    };

    struct Room {
        int id = -1;
        std::string name;
        int round = 0;
        bool round_active = false;
        std::chrono::steady_clock::time_point deadline;
    };

    struct Player {
        int id = -1;
        std::string name;
        std::string token;
        bool connected = false;
        int connection_id = -1;
        int room_id = 0;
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
    void handle_rooms(const std::shared_ptr<Connection>& connection);
    void handle_create_room(const std::shared_ptr<Connection>& connection, const Message& message);
    void handle_join_room(const std::shared_ptr<Connection>& connection, const Message& message);
    void handle_leave_room(const std::shared_ptr<Connection>& connection);

    void on_disconnect(const std::shared_ptr<Connection>& connection);
    void check_heartbeats();
    void check_round_timers();

    // Helpers; all *_locked helpers require mutex_ to be held.
    [[nodiscard]] Player* find_connection_player_locked(const std::shared_ptr<Connection>& connection);
    [[nodiscard]] Room* room_of_locked(const Player& player);
    [[nodiscard]] std::vector<std::shared_ptr<Connection>> connected_connections_locked() const;
    [[nodiscard]] std::vector<std::shared_ptr<Connection>> connected_connections_in_room_locked(int room_id) const;
    [[nodiscard]] int connected_count_in_room_locked(int room_id) const;
    bool join_room_locked(Player& player, Room& room, const std::shared_ptr<Connection>& connection,
                          std::string* error_code, std::string* error_detail);
    void start_round_locked(Room& room);
    void maybe_finish_round_locked(Room& room, const std::string& reason);
    void timeout_round_locked(Room& room);
    Message make_round_message_locked(const Room& room) const;
    std::string make_token_locked();
    static std::string sanitize_name(const std::string& raw);

    void send_message(const std::shared_ptr<Connection>& connection, const Message& message);
    void send_error(const std::shared_ptr<Connection>& connection, const std::string& code,
                    const std::string& detail);
    void broadcast(const Message& message, const std::vector<std::shared_ptr<Connection>>& connections);

    ArenaConfig config_;
    Level level_;
    TcpSocket listener_;
    std::shared_ptr<TlsServerContext> tls_context_;
    std::atomic<bool> running_{false};
    std::thread accept_thread_;

    mutable std::mutex mutex_;
    std::map<int, Player> players_;
    std::map<int, Room> rooms_;
    std::unordered_map<int, std::shared_ptr<Connection>> connections_;
    std::vector<std::string> replay_;
    int next_player_id_ = 1;
    int next_connection_id_ = 1;
    int next_room_id_ = 2; // room 1 is the default "lobby"
};

} // namespace prefix::net
