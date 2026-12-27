#include "prefix/arena_server.hpp"

#include "prefix/crypto.hpp"
#include "prefix/vlsm.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace prefix::net {
namespace {

std::string join_errors(const std::vector<std::string>& errors) {
    std::string out;
    for (std::size_t i = 0; i < errors.size(); ++i) {
        if (i > 0) {
            out += "; ";
        }
        out += errors[i];
    }
    return out;
}

std::string plan_summary(const std::vector<Allocation>& allocations) {
    std::string out;
    for (std::size_t i = 0; i < allocations.size(); ++i) {
        if (i > 0) {
            out += ";";
        }
        out += allocations[i].subnet + "=" + format_prefix(allocations[i].prefix);
    }
    return out;
}

bool parse_int_strict(std::string_view text, int& out) {
    if (text.empty()) {
        return false;
    }
    int value = 0;
    for (const char ch : text) {
        if (ch < '0' || ch > '9') {
            return false;
        }
        value = value * 10 + (ch - '0');
        if (value > 100000000) {
            return false;
        }
    }
    out = value;
    return true;
}

std::string room_phase(const bool round_active) {
    return round_active ? "playing" : "waiting";
}

} // namespace

ArenaServer::ArenaServer(ArenaConfig config) : config_(std::move(config)) {
    if (config_.level_text.empty()) {
        config_.level_text = default_level_text();
    }
    if (config_.heartbeat_timeout_ms <= 0) {
        config_.heartbeat_timeout_ms = 5000;
    }
    if (config_.max_room_players == 0) {
        config_.max_room_players = 16;
    }
    level_ = parse_level(config_.level_text); // throws LevelError on bad level
    Room lobby;
    lobby.id = 1;
    lobby.name = "lobby";
    rooms_.emplace(lobby.id, lobby);
    next_room_id_ = 2;
}

ArenaServer::~ArenaServer() {
    stop();
}

bool ArenaServer::start(std::string* error) {
    if (running_.load()) {
        return true;
    }
#ifdef PREFIX_HAS_TLS
    if (config_.tls) {
        std::string tls_error;
        tls_context_ = std::make_shared<TlsServerContext>(config_.tls_cert_file, config_.tls_cert_password,
                                                          &tls_error);
        if (tls_context_->impl() == nullptr) {
            if (error != nullptr) {
                *error = tls_error.empty() ? "TLS context initialization failed" : tls_error;
            }
            tls_context_.reset();
            return false;
        }
    }
#else
    if (config_.tls) {
        if (error != nullptr) {
            *error = "TLS support not built (configure with PREFIX_ENABLE_TLS=ON)";
        }
        return false;
    }
#endif

    std::string local_error;
    if (!listener_.open_listener(config_.port, 16, &local_error)) {
        if (error != nullptr) {
            *error = local_error;
        }
        tls_context_.reset();
        return false;
    }
    config_.port = listener_.local_port();
    running_.store(true);
    accept_thread_ = std::thread([this]() { accept_loop(); });
    return true;
}

void ArenaServer::stop() {
    running_.store(false);
    listener_.close();
    if (accept_thread_.joinable()) {
        accept_thread_.join();
    }

    std::vector<std::shared_ptr<Connection>> connections;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        connections.reserve(connections_.size());
        for (auto& entry : connections_) {
            connections.push_back(entry.second);
        }
    }
    for (const auto& connection : connections) {
        if (connection->transport) {
            connection->transport->close();
        }
    }
    for (const auto& connection : connections) {
        if (connection->thread.joinable()) {
            connection->thread.join();
        }
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        connections_.clear();
    }
    tls_context_.reset();
}

std::string ArenaServer::replay_text() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string out;
    for (std::size_t i = 0; i < replay_.size(); ++i) {
        if (i > 0) {
            out.push_back('\n');
        }
        out += replay_[i];
    }
    return out;
}

void ArenaServer::accept_loop() {
    while (running_.load()) {
        if (!listener_.wait_readable(50)) {
            continue;
        }
        std::optional<TcpSocket> client = listener_.accept();
        if (!client.has_value()) {
            if (!running_.load()) {
                break;
            }
            continue;
        }
        auto connection = std::make_shared<Connection>();
        if (config_.tls) {
            connection->transport = std::make_unique<TlsTransport>(std::move(*client), tls_context_);
        } else {
            connection->transport = std::make_unique<TcpTransport>(std::move(*client));
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            connection->id = next_connection_id_++;
            connections_[connection->id] = connection;
        }
        connection->thread = std::thread([this, connection]() { handle_connection(connection); });
    }
}

void ArenaServer::handle_connection(const std::shared_ptr<Connection>& connection) {
    if (auto* tls = dynamic_cast<TlsTransport*>(connection->transport.get())) {
        std::string error;
        if (!tls->handshake(5000, &error)) {
            connection->transport->close();
            return; // handshake failed; connection is simply dropped
        }
    }

    FrameDecoder decoder;
    char buffer[4096];
    while (running_.load()) {
        std::size_t received = 0;
        const int status = connection->transport->recv_some(buffer, sizeof(buffer), 50, received);
        if (status < 0) {
            break; // peer closed or socket error
        }
        if (status > 0) {
            if (!decoder.feed(std::string_view(buffer, received))) {
                send_error(connection, "bad_frame", "invalid frame length");
                break;
            }
            while (decoder.has_frame()) {
                const std::string payload = decoder.pop_frame();
                const std::optional<Message> message = decode_message(payload);
                if (!message.has_value()) {
                    send_error(connection, "bad_message", "cannot decode message payload");
                    continue;
                }
                handle_message(connection, *message);
            }
            if (decoder.failed()) {
                break;
            }
        }
        check_heartbeats();
        check_round_timers();
    }
    on_disconnect(connection);
}

void ArenaServer::handle_message(const std::shared_ptr<Connection>& connection, const Message& message) {
    try {
        if (message.type == "HELLO") {
            handle_hello(connection, message);
        } else if (message.type == "HEARTBEAT") {
            handle_heartbeat(connection, message);
        } else if (message.type == "START") {
            handle_start(connection);
        } else if (message.type == "SUBMIT") {
            handle_submit(connection, message);
        } else if (message.type == "REPLAY") {
            handle_replay(connection);
        } else if (message.type == "ROOMS") {
            handle_rooms(connection);
        } else if (message.type == "CREATE_ROOM") {
            handle_create_room(connection, message);
        } else if (message.type == "JOIN_ROOM") {
            handle_join_room(connection, message);
        } else if (message.type == "LEAVE_ROOM") {
            handle_leave_room(connection);
        } else {
            send_error(connection, "unknown_type", "unknown message type: " + message.type);
        }
    } catch (const std::exception& e) {
        send_error(connection, "server_error", e.what());
    }
}

ArenaServer::Player* ArenaServer::find_connection_player_locked(
    const std::shared_ptr<Connection>& connection) {
    if (connection->player_id < 0) {
        return nullptr;
    }
    const auto found = players_.find(connection->player_id);
    if (found == players_.end() || found->second.connection_id != connection->id) {
        return nullptr;
    }
    return &found->second;
}

ArenaServer::Room* ArenaServer::room_of_locked(const Player& player) {
    const auto found = rooms_.find(player.room_id);
    return found == rooms_.end() ? nullptr : &found->second;
}

std::vector<std::shared_ptr<ArenaServer::Connection>> ArenaServer::connected_connections_locked() const {
    std::vector<std::shared_ptr<Connection>> result;
    for (const auto& entry : players_) {
        const Player& player = entry.second;
        if (!player.connected || player.connection_id < 0) {
            continue;
        }
        const auto found = connections_.find(player.connection_id);
        if (found != connections_.end()) {
            result.push_back(found->second);
        }
    }
    return result;
}

std::vector<std::shared_ptr<ArenaServer::Connection>> ArenaServer::connected_connections_in_room_locked(
    int room_id) const {
    std::vector<std::shared_ptr<Connection>> result;
    for (const auto& entry : players_) {
        const Player& player = entry.second;
        if (!player.connected || player.connection_id < 0 || player.room_id != room_id) {
            continue;
        }
        const auto found = connections_.find(player.connection_id);
        if (found != connections_.end()) {
            result.push_back(found->second);
        }
    }
    return result;
}

int ArenaServer::connected_count_in_room_locked(int room_id) const {
    int count = 0;
    for (const auto& entry : players_) {
        if (entry.second.connected && entry.second.room_id == room_id) {
            ++count;
        }
    }
    return count;
}

std::string ArenaServer::make_token_locked() {
    for (;;) {
        const std::string token = secure_random_hex(16);
        bool unique = true;
        for (const auto& entry : players_) {
            if (entry.second.token == token) {
                unique = false;
                break;
            }
        }
        if (unique) {
            return token;
        }
    }
}

std::string ArenaServer::sanitize_name(const std::string& raw) {
    std::string out;
    for (const char ch : raw) {
        if (out.size() >= 24) {
            break;
        }
        const bool allowed = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                             (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
        out.push_back(allowed ? ch : '_');
    }
    return out;
}

Message ArenaServer::make_round_message_locked(const Room& room) const {
    Message message;
    message.type = "ROUND";
    message.fields["round"] = std::to_string(room.round);
    message.fields["level_name"] = level_.name;
    message.fields["level"] = config_.level_text;
    message.fields["timeout_ms"] =
        std::to_string(config_.round_timeout_ms > 0 ? config_.round_timeout_ms : 0);
    return message;
}

bool ArenaServer::join_room_locked(Player& player, Room& room,
                                   const std::shared_ptr<Connection>& connection,
                                   std::string* error_code, std::string* error_detail) {
    (void)connection;
    if (player.room_id == room.id) {
        return true;
    }
    int occupied = 0;
    for (const auto& entry : players_) {
        if (entry.second.id != player.id && entry.second.connected && entry.second.room_id == room.id) {
            ++occupied;
        }
    }
    if (static_cast<std::size_t>(occupied) >= config_.max_room_players) {
        if (error_code != nullptr) {
            *error_code = "room_full";
        }
        if (error_detail != nullptr) {
            *error_detail = "room is full";
        }
        return false;
    }

    Room* previous_room = room_of_locked(player);
    player.room_id = room.id;
    player.submitted = false;
    player.best_score = -1;
    player.last_score = 0;
    player.last_stars = 0;
    player.last_plan.clear();

    if (previous_room != nullptr && previous_room->round_active) {
        maybe_finish_round_locked(*previous_room, "all_submitted");
    }
    return true;
}

void ArenaServer::start_round_locked(Room& room) {
    ++room.round;
    room.round_active = true;
    if (config_.round_timeout_ms > 0) {
        room.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(config_.round_timeout_ms);
    } else {
        room.deadline = std::chrono::steady_clock::time_point::max();
    }
    for (auto& entry : players_) {
        Player& player = entry.second;
        if (player.room_id == room.id) {
            player.submitted = false;
            player.last_plan.clear();
        }
    }
    broadcast(make_round_message_locked(room), connected_connections_in_room_locked(room.id));
}

void ArenaServer::maybe_finish_round_locked(Room& room, const std::string& reason) {
    if (!room.round_active) {
        return;
    }
    std::vector<Player*> in_room;
    for (auto& entry : players_) {
        Player& player = entry.second;
        if (player.connected && player.room_id == room.id) {
            in_room.push_back(&player);
        }
    }
    if (in_room.empty()) {
        room.round_active = false;
        return;
    }
    if (reason != "timeout") {
        for (const Player* player : in_room) {
            if (!player->submitted) {
                return;
            }
        }
    }

    room.round_active = false;
    std::vector<Player*> ranking = in_room;
    std::sort(ranking.begin(), ranking.end(), [](const Player* lhs, const Player* rhs) {
        if (lhs->best_score != rhs->best_score) {
            return lhs->best_score > rhs->best_score;
        }
        return lhs->id < rhs->id;
    });

    std::string leaderboard;
    for (std::size_t i = 0; i < ranking.size(); ++i) {
        if (i > 0) {
            leaderboard += "; ";
        }
        leaderboard += ranking[i]->name + ":" + std::to_string(ranking[i]->best_score) + ":" +
                       std::to_string(ranking[i]->last_stars);
    }
    std::string winner = "draw";
    if (!ranking.empty()) {
        const int top_score = ranking.front()->best_score;
        int top_count = 0;
        for (const Player* candidate : ranking) {
            if (candidate->best_score == top_score) {
                ++top_count;
            }
        }
        if (top_count == 1 && top_score >= 0) {
            winner = ranking.front()->name;
        }
    }

    Message round_end;
    round_end.type = "ROUND_END";
    round_end.fields["round"] = std::to_string(room.round);
    round_end.fields["winner"] = winner;
    round_end.fields["leaderboard"] = leaderboard;
    round_end.fields["reason"] = reason;
    broadcast(round_end, connected_connections_in_room_locked(room.id));
}

void ArenaServer::timeout_round_locked(Room& room) {
    if (!room.round_active) {
        return;
    }
    for (auto& entry : players_) {
        Player& player = entry.second;
        if (!player.connected || player.room_id != room.id || player.submitted) {
            continue;
        }
        player.submitted = true;
        player.last_score = 0;
        player.last_stars = 0;
        player.last_plan.clear();
        player.best_score = std::max(player.best_score, 0);
        replay_.push_back("round=" + std::to_string(room.round) + " player=" + player.name +
                          " valid=0 score=0 stars=0 timeout=1 plan= room=" + room.name);
        Message scored;
        scored.type = "SCORED";
        scored.fields["round"] = std::to_string(room.round);
        scored.fields["valid"] = "0";
        scored.fields["score"] = "0";
        scored.fields["stars"] = "0";
        scored.fields["errors"] = "round timeout";
        const auto connection_it = connections_.find(player.connection_id);
        if (connection_it != connections_.end()) {
            send_message(connection_it->second, scored);
        }
    }
    maybe_finish_round_locked(room, "timeout");
}

void ArenaServer::handle_hello(const std::shared_ptr<Connection>& connection, const Message& message) {
    const std::string raw_name = message.get("name");
    const std::string password = message.get("password");
    const std::string requested_token = message.get("token");
    const std::string room_text = message.get("room");

    std::lock_guard<std::mutex> lock(mutex_);
    Player* player = nullptr;
    if (!requested_token.empty()) {
        for (auto& entry : players_) {
            if (constant_time_equal(entry.second.token, requested_token)) {
                player = &entry.second;
                break;
            }
        }
    }

    if (player == nullptr) {
        if (!config_.users.empty()) {
            const std::string name = sanitize_name(raw_name);
            const auto user_it = config_.users.find(name);
            if (name.empty() || user_it == config_.users.end() ||
                !verify_password(user_it->second, password)) {
                send_error(connection, "auth_failed", "invalid name or password");
                return;
            }
            for (auto& entry : players_) {
                if (entry.second.name == name) {
                    player = &entry.second;
                    break;
                }
            }
            if (player == nullptr) {
                const int new_id = next_player_id_++;
                Player created;
                created.id = new_id;
                created.name = name;
                created.token = make_token_locked();
                players_.emplace(new_id, created);
                player = &players_.at(new_id);
            } else {
                player->token = make_token_locked(); // fresh token on password login
            }
        } else {
            const std::string cleaned = sanitize_name(raw_name);
            const int new_id = next_player_id_++;
            Player created;
            created.id = new_id;
            created.name = cleaned.empty() ? ("player" + std::to_string(new_id)) : cleaned;
            created.token = make_token_locked();
            players_.emplace(new_id, created);
            player = &players_.at(new_id);
        }
    }

    int desired_room = player->room_id;
    int requested_room = 0;
    if (!room_text.empty() && parse_int_strict(room_text, requested_room) && requested_room > 0) {
        desired_room = requested_room;
    }
    if (desired_room <= 0 || rooms_.find(desired_room) == rooms_.end()) {
        desired_room = 1;
    }
    if (player->room_id == 0) {
        desired_room = rooms_.find(desired_room) != rooms_.end() ? desired_room : 1;
    }
    if (player->room_id != desired_room) {
        Room& target = rooms_.at(desired_room);
        std::string code;
        std::string detail;
        if (!join_room_locked(*player, target, connection, &code, &detail)) {
            if (desired_room != 1) {
                Room& lobby = rooms_.at(1);
                if (!join_room_locked(*player, lobby, connection, &code, &detail)) {
                    send_error(connection, code, detail);
                    return;
                }
            } else {
                send_error(connection, code, detail);
                return;
            }
        }
    }

    if (player->connected && player->connection_id >= 0 && player->connection_id != connection->id) {
        const auto old_it = connections_.find(player->connection_id);
        if (old_it != connections_.end()) {
            old_it->second->player_id = -1;
            send_error(old_it->second, "superseded", "session resumed from another connection");
        }
    }

    player->connected = true;
    player->connection_id = connection->id;
    player->last_seen = std::chrono::steady_clock::now();
    connection->player_id = player->id;

    Room* room = room_of_locked(*player);
    Message welcome;
    welcome.type = "WELCOME";
    welcome.fields["id"] = std::to_string(player->id);
    welcome.fields["name"] = player->name;
    welcome.fields["token"] = player->token;
    welcome.fields["round"] = std::to_string(room != nullptr ? room->round : 0);
    welcome.fields["phase"] = room != nullptr ? room_phase(room->round_active) : "waiting";
    welcome.fields["room"] = std::to_string(player->room_id);
    welcome.fields["room_name"] = room != nullptr ? room->name : "";
    welcome.fields["players"] =
        std::to_string(connected_count_in_room_locked(player->room_id));
    send_message(connection, welcome);

    if (room != nullptr && room->round_active && !player->submitted) {
        send_message(connection, make_round_message_locked(*room));
    }
}

void ArenaServer::handle_start(const std::shared_ptr<Connection>& connection) {
    std::lock_guard<std::mutex> lock(mutex_);
    Player* player = find_connection_player_locked(connection);
    if (player == nullptr) {
        send_error(connection, "not_authenticated", "send HELLO first");
        return;
    }
    Room* room = room_of_locked(*player);
    if (room == nullptr) {
        send_error(connection, "not_in_room", "join a room first");
        return;
    }
    if (room->round_active) {
        send_error(connection, "already_playing", "a round is already active");
        return;
    }
    start_round_locked(*room);
}

void ArenaServer::handle_submit(const std::shared_ptr<Connection>& connection, const Message& message) {
    std::lock_guard<std::mutex> lock(mutex_);
    Player* player = find_connection_player_locked(connection);
    if (player == nullptr) {
        send_error(connection, "not_authenticated", "send HELLO first");
        return;
    }
    Room* room = room_of_locked(*player);
    if (room == nullptr) {
        send_error(connection, "not_in_room", "join a room first");
        return;
    }
    if (!room->round_active) {
        send_error(connection, "no_round", "no active round; send START first");
        return;
    }
    if (player->submitted) {
        send_error(connection, "already_submitted", "plan already submitted for this round");
        return;
    }

    std::vector<Allocation> allocations;
    std::vector<std::string> parse_errors;
    for (const auto& entry : message.fields) {
        const std::optional<IpPrefix> parsed = parse_prefix(entry.second);
        if (!parsed.has_value()) {
            parse_errors.push_back("invalid prefix for " + entry.first + ": " + entry.second);
        } else {
            allocations.push_back(Allocation{entry.first, *parsed});
        }
    }
    PlanScore plan_score;
    const bool parse_ok = parse_errors.empty();
    if (parse_ok) {
        plan_score = score_plan(level_, allocations);
    }
    const bool valid = parse_ok && plan_score.valid;
    const std::vector<std::string>& errors = parse_ok ? plan_score.errors : parse_errors;

    player->submitted = true;
    player->last_score = valid ? plan_score.score : 0;
    player->last_stars = valid ? plan_score.stars : 0;
    player->best_score = std::max(player->best_score, player->last_score);
    const std::string summary = plan_summary(allocations);
    player->last_plan = summary;
    replay_.push_back("round=" + std::to_string(room->round) + " player=" + player->name +
                      " valid=" + (valid ? "1" : "0") + " score=" + std::to_string(player->last_score) +
                      " stars=" + std::to_string(player->last_stars) + " plan=" + summary +
                      " room=" + room->name);

    Message scored;
    scored.type = "SCORED";
    scored.fields["round"] = std::to_string(room->round);
    scored.fields["valid"] = valid ? "1" : "0";
    scored.fields["score"] = std::to_string(player->last_score);
    scored.fields["stars"] = std::to_string(player->last_stars);
    scored.fields["errors"] = join_errors(errors);
    send_message(connection, scored);

    maybe_finish_round_locked(*room, "all_submitted");
}

void ArenaServer::handle_heartbeat(const std::shared_ptr<Connection>& connection, const Message& message) {
    const std::string seq = message.get("seq");
    {
        std::lock_guard<std::mutex> lock(mutex_);
        Player* player = find_connection_player_locked(connection);
        if (player == nullptr) {
            send_error(connection, "not_authenticated", "send HELLO first");
            return;
        }
        player->last_seen = std::chrono::steady_clock::now();
    }
    Message ack;
    ack.type = "HEARTBEAT_ACK";
    ack.fields["seq"] = seq;
    send_message(connection, ack);
}

void ArenaServer::handle_replay(const std::shared_ptr<Connection>& connection) {
    std::lock_guard<std::mutex> lock(mutex_);
    const Player* player = find_connection_player_locked(connection);
    if (player == nullptr) {
        send_error(connection, "not_authenticated", "send HELLO first");
        return;
    }
    std::string text;
    for (std::size_t i = 0; i < replay_.size(); ++i) {
        if (i > 0) {
            text.push_back('\n');
        }
        text += replay_[i];
    }
    Message reply;
    reply.type = "REPLAY";
    reply.fields["data"] = text;
    send_message(connection, reply);
}

void ArenaServer::handle_rooms(const std::shared_ptr<Connection>& connection) {
    std::lock_guard<std::mutex> lock(mutex_);
    const Player* player = find_connection_player_locked(connection);
    if (player == nullptr) {
        send_error(connection, "not_authenticated", "send HELLO first");
        return;
    }
    std::string rooms;
    for (const auto& entry : rooms_) {
        const Room& room = entry.second;
        if (!rooms.empty()) {
            rooms += "; ";
        }
        rooms += std::to_string(room.id) + ":" + room.name + ":" +
                 std::to_string(connected_count_in_room_locked(room.id)) + ":" +
                 room_phase(room.round_active);
    }
    Message list;
    list.type = "ROOM_LIST";
    list.fields["rooms"] = rooms;
    list.fields["count"] = std::to_string(rooms_.size());
    send_message(connection, list);
}

void ArenaServer::handle_create_room(const std::shared_ptr<Connection>& connection, const Message& message) {
    std::lock_guard<std::mutex> lock(mutex_);
    Player* player = find_connection_player_locked(connection);
    if (player == nullptr) {
        send_error(connection, "not_authenticated", "send HELLO first");
        return;
    }
    const int room_id = next_room_id_++;
    const std::string base_name = sanitize_name(message.get("name"));
    std::string name = base_name.empty() ? ("room" + std::to_string(room_id)) : base_name;
    const auto name_taken = [this](const std::string& candidate) {
        for (const auto& entry : rooms_) {
            if (entry.second.name == candidate) {
                return true;
            }
        }
        return false;
    };
    if (name_taken(name)) {
        for (int suffix = 1;; ++suffix) {
            const std::string candidate = name + "-" + std::to_string(suffix);
            if (!name_taken(candidate)) {
                name = candidate;
                break;
            }
        }
    }
    Room room;
    room.id = room_id;
    room.name = name;
    rooms_.emplace(room_id, room);
    Room& created = rooms_.at(room_id);
    std::string code;
    std::string detail;
    if (!join_room_locked(*player, created, connection, &code, &detail)) {
        rooms_.erase(room_id);
        send_error(connection, code, detail);
        return;
    }
    Message joined;
    joined.type = "ROOM_JOINED";
    joined.fields["room"] = std::to_string(created.id);
    joined.fields["name"] = created.name;
    joined.fields["phase"] = room_phase(created.round_active);
    send_message(connection, joined);
}

void ArenaServer::handle_join_room(const std::shared_ptr<Connection>& connection, const Message& message) {
    std::lock_guard<std::mutex> lock(mutex_);
    Player* player = find_connection_player_locked(connection);
    if (player == nullptr) {
        send_error(connection, "not_authenticated", "send HELLO first");
        return;
    }
    int room_id = 0;
    if (!parse_int_strict(message.get("room"), room_id) || rooms_.find(room_id) == rooms_.end()) {
        send_error(connection, "room_not_found", "no such room");
        return;
    }
    Room& target = rooms_.at(room_id);
    std::string code;
    std::string detail;
    if (!join_room_locked(*player, target, connection, &code, &detail)) {
        send_error(connection, code, detail);
        return;
    }
    Message joined;
    joined.type = "ROOM_JOINED";
    joined.fields["room"] = std::to_string(target.id);
    joined.fields["name"] = target.name;
    joined.fields["phase"] = room_phase(target.round_active);
    send_message(connection, joined);
    if (target.round_active && !player->submitted) {
        send_message(connection, make_round_message_locked(target));
    }
}

void ArenaServer::handle_leave_room(const std::shared_ptr<Connection>& connection) {
    std::lock_guard<std::mutex> lock(mutex_);
    Player* player = find_connection_player_locked(connection);
    if (player == nullptr) {
        send_error(connection, "not_authenticated", "send HELLO first");
        return;
    }
    if (player->room_id == 0) {
        send_error(connection, "not_in_room", "not in any room");
        return;
    }
    const int old_room_id = player->room_id;
    Room* old_room = room_of_locked(*player);
    player->room_id = 0;
    player->submitted = false;
    player->best_score = -1;
    player->last_score = 0;
    player->last_stars = 0;
    player->last_plan.clear();
    if (old_room != nullptr && old_room->round_active) {
        maybe_finish_round_locked(*old_room, "all_submitted");
    }
    Message left;
    left.type = "LEFT_ROOM";
    left.fields["room"] = std::to_string(old_room_id);
    send_message(connection, left);
}

void ArenaServer::on_disconnect(const std::shared_ptr<Connection>& connection) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (connection->player_id < 0) {
        return;
    }
    const auto found = players_.find(connection->player_id);
    if (found != players_.end() && found->second.connection_id == connection->id) {
        Player& player = found->second;
        player.connected = false;
        player.connection_id = -1;
        Room* room = room_of_locked(player);
        if (room != nullptr && room->round_active) {
            maybe_finish_round_locked(*room, "all_submitted");
        }
    }
    connection->player_id = -1;
}

void ArenaServer::check_heartbeats() {
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& entry : players_) {
        Player& player = entry.second;
        if (!player.connected) {
            continue;
        }
        const auto elapsed =
            std::chrono::duration_cast<std::chrono::milliseconds>(now - player.last_seen).count();
        if (elapsed > config_.heartbeat_timeout_ms) {
            player.connected = false;
            const auto conn_it = connections_.find(player.connection_id);
            if (conn_it != connections_.end()) {
                conn_it->second->player_id = -1;
            }
            player.connection_id = -1;
        }
    }
    for (auto& entry : rooms_) {
        if (entry.second.round_active) {
            maybe_finish_round_locked(entry.second, "all_submitted");
        }
    }
}

void ArenaServer::check_round_timers() {
    if (config_.round_timeout_ms <= 0) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& entry : rooms_) {
        Room& room = entry.second;
        if (room.round_active && now >= room.deadline) {
            timeout_round_locked(room);
        }
    }
}

void ArenaServer::send_message(const std::shared_ptr<Connection>& connection, const Message& message) {
    if (!connection || !connection->transport || !connection->transport->valid()) {
        return;
    }
    std::vector<std::uint8_t> frame;
    try {
        frame = encode_frame(encode_message(message));
    } catch (const std::exception&) {
        return;
    }
    std::lock_guard<std::mutex> lock(connection->send_mutex);
    (void)connection->transport->send_all(frame.data(), frame.size());
}

void ArenaServer::send_error(const std::shared_ptr<Connection>& connection, const std::string& code,
                             const std::string& detail) {
    Message error;
    error.type = "ERROR";
    error.fields["code"] = code;
    error.fields["detail"] = detail;
    send_message(connection, error);
}

void ArenaServer::broadcast(const Message& message,
                            const std::vector<std::shared_ptr<Connection>>& connections) {
    for (const auto& connection : connections) {
        send_message(connection, message);
    }
}

} // namespace prefix::net
