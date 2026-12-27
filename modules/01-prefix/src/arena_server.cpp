#include "prefix/arena_server.hpp"

#include "prefix/vlsm.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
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

} // namespace

ArenaServer::ArenaServer(ArenaConfig config)
    : config_(std::move(config)), rng_(config_.seed) {
    if (config_.level_text.empty()) {
        config_.level_text = default_level_text();
    }
    if (config_.heartbeat_timeout_ms <= 0) {
        config_.heartbeat_timeout_ms = 5000;
    }
    level_ = parse_level(config_.level_text); // throws LevelError on bad level
}

ArenaServer::~ArenaServer() {
    stop();
}

bool ArenaServer::start(std::string* error) {
    if (running_.load()) {
        return true;
    }
    std::string local_error;
    if (!listener_.open_listener(config_.port, 16, &local_error)) {
        if (error != nullptr) {
            *error = local_error;
        }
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
        connection->socket.close();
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
        {
            std::lock_guard<std::mutex> lock(mutex_);
            connection->id = next_connection_id_++;
            connection->socket = std::move(*client);
            connections_[connection->id] = connection;
        }
        connection->thread = std::thread([this, connection]() { handle_connection(connection); });
    }
}

void ArenaServer::handle_connection(const std::shared_ptr<Connection>& connection) {
    FrameDecoder decoder;
    char buffer[4096];
    while (running_.load()) {
        std::size_t received = 0;
        const int status = connection->socket.recv_some(buffer, sizeof(buffer), 50, received);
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

std::string ArenaServer::make_token_locked() {
    for (;;) {
        std::ostringstream out;
        out << std::hex << rng_() << rng_();
        const std::string token = out.str();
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

void ArenaServer::handle_hello(const std::shared_ptr<Connection>& connection, const Message& message) {
    const std::string requested_token = message.get("token");
    const std::string raw_name = message.get("name");

    std::shared_ptr<Connection> old_connection;
    Message welcome;
    Message round_message;
    bool send_round = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        Player* player = nullptr;
        int player_id = -1;
        if (!requested_token.empty()) {
            for (auto& entry : players_) {
                if (entry.second.token == requested_token) {
                    player = &entry.second;
                    player_id = entry.first;
                    break;
                }
            }
        }
        if (player == nullptr) {
            player_id = next_player_id_++;
            Player created;
            created.id = player_id;
            created.token = make_token_locked();
            created.name = sanitize_name(raw_name);
            players_[player_id] = created;
            player = &players_[player_id];
        }
        if (!raw_name.empty()) {
            const std::string cleaned = sanitize_name(raw_name);
            if (!cleaned.empty()) {
                player->name = cleaned;
            }
        }
        if (player->name.empty()) {
            player->name = "player" + std::to_string(player_id);
        }

        if (player->connected && player->connection_id >= 0 &&
            player->connection_id != connection->id) {
            const auto old_it = connections_.find(player->connection_id);
            if (old_it != connections_.end()) {
                old_connection = old_it->second;
                old_connection->player_id = -1;
            }
        }

        player->connected = true;
        player->connection_id = connection->id;
        player->last_seen = std::chrono::steady_clock::now();
        connection->player_id = player_id;

        int connected_count = 0;
        for (const auto& entry : players_) {
            if (entry.second.connected) {
                ++connected_count;
            }
        }
        welcome.type = "WELCOME";
        welcome.fields["id"] = std::to_string(player->id);
        welcome.fields["name"] = player->name;
        welcome.fields["token"] = player->token;
        welcome.fields["round"] = std::to_string(round_);
        welcome.fields["phase"] = round_active_ ? "playing" : "waiting";
        welcome.fields["players"] = std::to_string(connected_count);

        if (round_active_ && !player->submitted) {
            round_message.type = "ROUND";
            round_message.fields["round"] = std::to_string(round_);
            round_message.fields["level_name"] = level_.name;
            round_message.fields["level"] = config_.level_text;
            send_round = true;
        }
    }

    if (old_connection) {
        send_error(old_connection, "superseded", "session resumed from another connection");
    }
    send_message(connection, welcome);
    if (send_round) {
        send_message(connection, round_message);
    }
}

void ArenaServer::handle_start(const std::shared_ptr<Connection>& connection) {
    std::vector<std::shared_ptr<Connection>> recipients;
    Message round_message;
    {
        std::unique_lock<std::mutex> lock(mutex_);
        Player* player = find_connection_player_locked(connection);
        if (player == nullptr) {
            send_error(connection, "not_authenticated", "send HELLO first");
            return;
        }
        if (round_active_) {
            send_error(connection, "already_playing", "a round is already active");
            return;
        }
        ++round_;
        round_active_ = true;
        for (auto& entry : players_) {
            entry.second.submitted = false;
            entry.second.last_plan.clear();
        }
        round_message.type = "ROUND";
        round_message.fields["round"] = std::to_string(round_);
        round_message.fields["level_name"] = level_.name;
        round_message.fields["level"] = config_.level_text;
        recipients = connected_connections_locked();
        lock.unlock();
    }
    broadcast(round_message, recipients);
}

void ArenaServer::handle_submit(const std::shared_ptr<Connection>& connection, const Message& message) {
    Message scored;
    Message round_end;
    std::vector<std::shared_ptr<Connection>> recipients;
    bool end_round = false;

    {
        std::unique_lock<std::mutex> lock(mutex_);
        Player* player = find_connection_player_locked(connection);
        if (player == nullptr) {
            send_error(connection, "not_authenticated", "send HELLO first");
            return;
        }
        if (!round_active_) {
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
        replay_.push_back("round=" + std::to_string(round_) + " player=" + player->name +
                          " valid=" + (valid ? "1" : "0") + " score=" + std::to_string(player->last_score) +
                          " stars=" + std::to_string(player->last_stars) + " plan=" + summary);

        scored.type = "SCORED";
        scored.fields["round"] = std::to_string(round_);
        scored.fields["valid"] = valid ? "1" : "0";
        scored.fields["score"] = std::to_string(player->last_score);
        scored.fields["stars"] = std::to_string(player->last_stars);
        scored.fields["errors"] = join_errors(errors);

        bool all_submitted = true;
        int connected_count = 0;
        for (const auto& entry : players_) {
            if (entry.second.connected) {
                ++connected_count;
                if (!entry.second.submitted) {
                    all_submitted = false;
                }
            }
        }
        if (all_submitted && connected_count > 0) {
            round_active_ = false;
            std::vector<const Player*> ranking;
            for (const auto& entry : players_) {
                if (entry.second.connected || entry.second.best_score >= 0) {
                    ranking.push_back(&entry.second);
                }
            }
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
            round_end.type = "ROUND_END";
            round_end.fields["round"] = std::to_string(round_);
            round_end.fields["winner"] = winner;
            round_end.fields["leaderboard"] = leaderboard;
            recipients = connected_connections_locked();
            end_round = true;
        }
        lock.unlock();
    }

    send_message(connection, scored);
    if (end_round) {
        broadcast(round_end, recipients);
    }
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
    std::string text;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        Player* player = find_connection_player_locked(connection);
        if (player == nullptr) {
            send_error(connection, "not_authenticated", "send HELLO first");
            return;
        }
        for (std::size_t i = 0; i < replay_.size(); ++i) {
            if (i > 0) {
                text.push_back('\n');
            }
            text += replay_[i];
        }
    }
    Message reply;
    reply.type = "REPLAY";
    reply.fields["data"] = text;
    send_message(connection, reply);
}

void ArenaServer::on_disconnect(const std::shared_ptr<Connection>& connection) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (connection->player_id < 0) {
        return;
    }
    const auto found = players_.find(connection->player_id);
    if (found != players_.end() && found->second.connection_id == connection->id) {
        found->second.connected = false;
        found->second.connection_id = -1;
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
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - player.last_seen).count();
        if (elapsed > config_.heartbeat_timeout_ms) {
            player.connected = false;
            const auto conn_it = connections_.find(player.connection_id);
            if (conn_it != connections_.end()) {
                conn_it->second->player_id = -1;
            }
            player.connection_id = -1;
        }
    }
}

void ArenaServer::send_message(const std::shared_ptr<Connection>& connection, const Message& message) {
    if (!connection || !connection->socket.valid()) {
        return;
    }
    std::vector<std::uint8_t> frame;
    try {
        frame = encode_frame(encode_message(message));
    } catch (const std::exception&) {
        return;
    }
    std::lock_guard<std::mutex> lock(connection->send_mutex);
    (void)connection->socket.send_all(frame.data(), frame.size());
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
