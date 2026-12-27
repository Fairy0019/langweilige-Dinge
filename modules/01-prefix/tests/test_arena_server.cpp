#include "test_framework.hpp"

#include "prefix/arena_server.hpp"
#include "prefix/net_protocol.hpp"
#include "prefix/tcp_socket.hpp"
#include "prefix/vlsm.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using namespace prefix;
using namespace prefix::net;

namespace {

struct TestClient {
    TcpSocket socket;
    FrameDecoder decoder;
    int id = -1;
    std::string token;

    bool connect(std::uint16_t port) {
        std::string error;
        return socket.connect("127.0.0.1", port, &error);
    }

    bool send(const Message& message) {
        try {
            const std::vector<std::uint8_t> frame = encode_frame(encode_message(message));
            return socket.send_all(frame.data(), frame.size());
        } catch (const std::exception&) {
            return false;
        }
    }

    std::optional<Message> recv(int timeout_ms) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        char buffer[4096];
        for (;;) {
            if (decoder.has_frame()) {
                const std::string payload = decoder.pop_frame();
                const std::optional<Message> message = decode_message(payload);
                CHECK(message.has_value());
                return message;
            }
            const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                                       deadline - std::chrono::steady_clock::now())
                                       .count();
            if (remaining <= 0) {
                return std::nullopt;
            }
            std::size_t received = 0;
            const int wait_ms = static_cast<int>(remaining < 50 ? remaining : 50);
            const int status = socket.recv_some(buffer, sizeof(buffer), wait_ms, received);
            if (status < 0) {
                return std::nullopt;
            }
            if (status > 0) {
                if (!decoder.feed(std::string_view(buffer, received))) {
                    return std::nullopt;
                }
            }
        }
    }

    Message expect(const std::string& type, int timeout_ms = 3000) {
        const std::optional<Message> message = recv(timeout_ms);
        CHECK(message.has_value());
        CHECK_EQ(message->type, type);
        return *message;
    }
};

Message make_hello(const std::string& name, const std::string& token = {}) {
    Message hello;
    hello.type = "HELLO";
    hello.fields["name"] = name;
    if (!token.empty()) {
        hello.fields["token"] = token;
    }
    return hello;
}

Message make_submit(const std::vector<Allocation>& allocations) {
    Message submit;
    submit.type = "SUBMIT";
    for (const Allocation& allocation : allocations) {
        submit.fields[allocation.subnet] = format_prefix(allocation.prefix);
    }
    return submit;
}

std::vector<Allocation> optimal_allocations(const Level& level) {
    const VlsmSolution solution = solve_vlsm(level);
    CHECK(solution.feasible);
    std::vector<Allocation> allocations;
    for (const SubnetAllocation& allocation : solution.allocations) {
        allocations.push_back(Allocation{allocation.subnet, allocation.prefix});
    }
    return allocations;
}

} // namespace

TEST_CASE(arena_server_multiplayer_round_reconnect_and_replay) {
    ArenaConfig config;
    config.port = 0;
    config.seed = 7;
    config.heartbeat_timeout_ms = 5000;
    ArenaServer server(config);
    std::string error;
    CHECK(server.start(&error));
    CHECK(server.port() != 0);
    CHECK(server.running());

    const Level level = parse_level(default_level_text());
    const std::vector<Allocation> optimal = optimal_allocations(level);

    TestClient alice;
    CHECK(alice.connect(server.port()));
    CHECK(alice.send(make_hello("alice")));
    const Message welcome_alice = alice.expect("WELCOME");
    CHECK_EQ(welcome_alice.get("name"), std::string("alice"));
    CHECK_EQ(welcome_alice.get("phase"), std::string("waiting"));
    CHECK(!welcome_alice.get("token").empty());
    alice.id = std::stoi(welcome_alice.get("id"));
    alice.token = welcome_alice.get("token");

    TestClient bob;
    CHECK(bob.connect(server.port()));
    CHECK(bob.send(make_hello("bob")));
    const Message welcome_bob = bob.expect("WELCOME");
    CHECK_EQ(welcome_bob.get("name"), std::string("bob"));
    CHECK(welcome_bob.get("token") != alice.token);
    bob.id = std::stoi(welcome_bob.get("id"));
    bob.token = welcome_bob.get("token");

    CHECK(alice.send(Message{"START", {}}));
    const Message round_alice = alice.expect("ROUND");
    const Message round_bob = bob.expect("ROUND");
    CHECK_EQ(round_alice.get("round"), std::string("1"));
    CHECK_EQ(round_bob.get("round"), std::string("1"));
    CHECK_EQ(round_alice.get("level_name"), std::string("vlsm-101"));
    CHECK(round_alice.get("level") == default_level_text());
    CHECK_EQ(parse_level(round_bob.get("level")).requests.size(), std::size_t{6});

    // Authoritative scoring: alice submits the optimal plan.
    CHECK(alice.send(make_submit(optimal)));
    const Message scored_alice = alice.expect("SCORED");
    CHECK_EQ(scored_alice.get("round"), std::string("1"));
    CHECK_EQ(scored_alice.get("valid"), std::string("1"));
    CHECK_EQ(scored_alice.get("score"), std::string("100"));
    CHECK_EQ(scored_alice.get("stars"), std::string("3"));

    // Bob sends an incomplete plan: the server rejects it and never trusts a
    // client-supplied score.
    Message bad_submit;
    bad_submit.type = "SUBMIT";
    bad_submit.fields["hq"] = "192.168.0.0/25";
    CHECK(bob.send(bad_submit));
    const Message scored_bob = bob.expect("SCORED");
    CHECK_EQ(scored_bob.get("valid"), std::string("0"));
    CHECK_EQ(scored_bob.get("score"), std::string("0"));
    CHECK(scored_bob.get("errors").find("missing subnet") != std::string::npos);

    const Message end_alice = alice.expect("ROUND_END");
    const Message end_bob = bob.expect("ROUND_END");
    CHECK_EQ(end_alice.get("round"), std::string("1"));
    CHECK_EQ(end_alice.get("winner"), std::string("alice"));
    CHECK(end_alice.get("leaderboard").find("alice:100:3") != std::string::npos);
    CHECK(end_bob.get("leaderboard").find("bob:0:0") != std::string::npos);

    CHECK(alice.send(Message{"HEARTBEAT", {{"seq", "5"}}}));
    const Message ack = alice.expect("HEARTBEAT_ACK");
    CHECK_EQ(ack.get("seq"), std::string("5"));

    CHECK(alice.send(Message{"REPLAY", {}}));
    const Message replay = alice.expect("REPLAY");
    CHECK(replay.get("data").find("round=1 player=alice valid=1 score=100") != std::string::npos);
    CHECK(replay.get("data").find("round=1 player=bob valid=0") != std::string::npos);
    CHECK(server.replay_text().find("player=alice") != std::string::npos);

    // Bob reconnects with his session token and keeps the same player id.
    const std::string bob_token = bob.token;
    bob.socket.close();
    TestClient bob_reconnected;
    CHECK(bob_reconnected.connect(server.port()));
    CHECK(bob_reconnected.send(make_hello("bob", bob_token)));
    const Message welcome_bob_again = bob_reconnected.expect("WELCOME");
    CHECK_EQ(welcome_bob_again.get("id"), welcome_bob.get("id"));
    CHECK_EQ(welcome_bob_again.get("name"), std::string("bob"));
    CHECK_EQ(welcome_bob_again.get("token"), bob_token);
    CHECK_EQ(welcome_bob_again.get("phase"), std::string("waiting"));

    // Round 2: both submit optimal plans -> draw.
    CHECK(alice.send(Message{"START", {}}));
    const Message round2_alice = alice.expect("ROUND");
    const Message round2_bob = bob_reconnected.expect("ROUND");
    CHECK_EQ(round2_alice.get("round"), std::string("2"));
    CHECK_EQ(round2_bob.get("round"), std::string("2"));

    CHECK(alice.send(make_submit(optimal)));
    const Message scored2_alice = alice.expect("SCORED");
    CHECK_EQ(scored2_alice.get("score"), std::string("100"));
    CHECK(bob_reconnected.send(make_submit(optimal)));
    const Message scored2_bob = bob_reconnected.expect("SCORED");
    CHECK_EQ(scored2_bob.get("score"), std::string("100"));
    CHECK_EQ(scored2_bob.get("stars"), std::string("3"));

    const Message end2_alice = alice.expect("ROUND_END");
    const Message end2_bob = bob_reconnected.expect("ROUND_END");
    CHECK_EQ(end2_alice.get("winner"), std::string("draw"));
    CHECK(end2_bob.get("leaderboard").find("alice:100:3") != std::string::npos);
    CHECK(end2_bob.get("leaderboard").find("bob:100:3") != std::string::npos);

    server.stop();
    CHECK(!server.running());
}

TEST_CASE(arena_server_solo_round_and_heartbeat_timeout) {
    ArenaConfig config;
    config.port = 0;
    config.seed = 9;
    config.heartbeat_timeout_ms = 150;
    ArenaServer server(config);
    std::string error;
    CHECK(server.start(&error));

    const Level level = parse_level(default_level_text());
    const std::vector<Allocation> optimal = optimal_allocations(level);

    TestClient solo;
    CHECK(solo.connect(server.port()));
    CHECK(solo.send(make_hello("solo")));
    const Message welcome = solo.expect("WELCOME");
    CHECK_EQ(welcome.get("name"), std::string("solo"));
    solo.id = std::stoi(welcome.get("id"));
    solo.token = welcome.get("token");

    CHECK(solo.send(Message{"START", {}}));
    const Message round = solo.expect("ROUND");
    CHECK_EQ(round.get("round"), std::string("1"));
    CHECK(solo.send(make_submit(optimal)));
    const Message scored = solo.expect("SCORED");
    CHECK_EQ(scored.get("score"), std::string("100"));
    const Message end = solo.expect("ROUND_END");
    CHECK_EQ(end.get("winner"), std::string("solo"));
    CHECK(end.get("leaderboard").find("solo:100:3") != std::string::npos);

    // Stay silent past the heartbeat timeout: the server detaches the session.
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(solo.send(Message{"HEARTBEAT", {{"seq", "1"}}}));
    const Message rejected = solo.expect("ERROR");
    CHECK_EQ(rejected.get("code"), std::string("not_authenticated"));

    // The session token still allows reconnecting.
    TestClient again;
    CHECK(again.connect(server.port()));
    CHECK(again.send(make_hello("solo", solo.token)));
    const Message welcome_again = again.expect("WELCOME");
    CHECK_EQ(welcome_again.get("id"), welcome.get("id"));
    CHECK_EQ(welcome_again.get("token"), solo.token);
    CHECK(again.send(Message{"HEARTBEAT", {{"seq", "2"}}}));
    const Message ack = again.expect("HEARTBEAT_ACK");
    CHECK_EQ(ack.get("seq"), std::string("2"));

    server.stop();
}
