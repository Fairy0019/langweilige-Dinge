#include "test_framework.hpp"

#include "prefix/arena_server.hpp"
#include "prefix/auth.hpp"
#include "prefix/net_protocol.hpp"
#include "prefix/tcp_socket.hpp"
#include "prefix/tls_socket.hpp"
#include "prefix/transport.hpp"
#include "prefix/vlsm.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace prefix;
using namespace prefix::net;

namespace {

std::string cert_path(const char* name) {
    return std::string(PREFIX_TEST_CERT_DIR) + "/" + name;
}

struct TestClient {
    std::unique_ptr<Transport> transport;
    FrameDecoder decoder;

    bool connect_plain(std::uint16_t port) {
        TcpSocket raw;
        std::string error;
        if (!raw.connect("127.0.0.1", port, &error)) {
            return false;
        }
        transport = std::make_unique<TcpTransport>(std::move(raw));
        return true;
    }

    bool connect_tls(std::uint16_t port) {
#ifdef PREFIX_HAS_TLS
        TcpSocket raw;
        std::string error;
        if (!raw.connect("127.0.0.1", port, &error)) {
            return false;
        }
        auto context = std::make_shared<TlsClientContext>(cert_path("server.crt"), false, &error);
        if (context->impl() == nullptr) {
            return false;
        }
        auto tls = std::make_unique<TlsTransport>(std::move(raw), context, "localhost");
        if (!tls->handshake(5000, &error)) {
            return false;
        }
        transport = std::move(tls);
        return true;
#else
        (void)port;
        return false;
#endif
    }

    bool send(const Message& message) {
        try {
            const std::vector<std::uint8_t> frame = encode_frame(encode_message(message));
            return transport && transport->send_all(frame.data(), frame.size());
        } catch (const std::exception&) {
            return false;
        }
    }

    std::optional<Message> recv(int timeout_ms) {
        if (!transport) {
            return std::nullopt;
        }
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
            const int status = transport->recv_some(buffer, sizeof(buffer), wait_ms, received);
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

Message make_hello(const std::string& name, const std::string& password = {},
                   const std::string& token = {}) {
    Message hello;
    hello.type = "HELLO";
    hello.fields["name"] = name;
    if (!password.empty()) {
        hello.fields["password"] = password;
    }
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

TEST_CASE(arena_auth_requires_password_or_token) {
    ArenaConfig config;
    config.port = 0;
    config.heartbeat_timeout_ms = 5000;
    std::string error;
    CHECK(add_user(config.users, "alice", "wonderland", 1000, &error));
    ArenaServer server(config);
    CHECK(server.start(&error));
    CHECK(server.port() != 0);

    TestClient client;
    CHECK(client.connect_plain(server.port()));
    CHECK(client.send(make_hello("alice", "wrong-password")));
    const Message failed = client.expect("ERROR");
    CHECK_EQ(failed.get("code"), std::string("auth_failed"));

    CHECK(client.send(make_hello("alice")));
    const Message missing_password = client.expect("ERROR");
    CHECK_EQ(missing_password.get("code"), std::string("auth_failed"));

    CHECK(client.send(make_hello("bob", "wonderland")));
    const Message unknown_user = client.expect("ERROR");
    CHECK_EQ(unknown_user.get("code"), std::string("auth_failed"));

    CHECK(client.send(make_hello("alice", "wonderland")));
    const Message welcome = client.expect("WELCOME");
    CHECK_EQ(welcome.get("name"), std::string("alice"));
    const std::string token = welcome.get("token");
    CHECK(!token.empty());

    // A stolen password-less HELLO cannot impersonate without the token.
    TestClient bad_reconnect;
    CHECK(bad_reconnect.connect_plain(server.port()));
    CHECK(bad_reconnect.send(make_hello("alice", "", "not-a-real-token")));
    const Message bad_token = bad_reconnect.expect("ERROR");
    CHECK_EQ(bad_token.get("code"), std::string("auth_failed"));

    // Reconnect with the session token does not need the password again.
    TestClient reconnect;
    CHECK(reconnect.connect_plain(server.port()));
    CHECK(reconnect.send(make_hello("alice", "", token)));
    const Message welcome_again = reconnect.expect("WELCOME");
    CHECK_EQ(welcome_again.get("id"), welcome.get("id"));
    CHECK_EQ(welcome_again.get("name"), std::string("alice"));
    CHECK_EQ(welcome_again.get("token"), token);

    server.stop();
}

TEST_CASE(arena_rooms_create_join_leave_and_isolated_rounds) {
    ArenaConfig config;
    config.port = 0;
    config.heartbeat_timeout_ms = 5000;
    config.max_room_players = 2;
    std::string error;
    ArenaServer server(config);
    CHECK(server.start(&error));

    const Level level = parse_level(default_level_text());
    const std::vector<Allocation> optimal = optimal_allocations(level);

    TestClient alice;
    TestClient bob;
    TestClient carol;
    CHECK(alice.connect_plain(server.port()));
    CHECK(bob.connect_plain(server.port()));
    CHECK(carol.connect_plain(server.port()));

    CHECK(alice.send(make_hello("alice")));
    const Message wa = alice.expect("WELCOME");
    CHECK_EQ(wa.get("room"), std::string("1"));
    CHECK_EQ(wa.get("room_name"), std::string("lobby"));
    CHECK(bob.send(make_hello("bob")));
    const Message wb = bob.expect("WELCOME");
    CHECK_EQ(wb.get("room"), std::string("1"));

    // Alice creates "office" and moves there, freeing a lobby slot for carol.
    CHECK(alice.send(Message{"CREATE_ROOM", {{"name", "office"}}}));
    const Message joined_office = alice.expect("ROOM_JOINED");
    CHECK_EQ(joined_office.get("room"), std::string("2"));
    CHECK_EQ(joined_office.get("name"), std::string("office"));
    CHECK_EQ(joined_office.get("phase"), std::string("waiting"));

    CHECK(carol.send(make_hello("carol")));
    const Message wc = carol.expect("WELCOME");
    CHECK_EQ(wc.get("room"), std::string("1"));
    CHECK_EQ(wc.get("room_name"), std::string("lobby"));

    CHECK(alice.send(Message{"ROOMS", {}}));
    const Message list_before = alice.expect("ROOM_LIST");
    CHECK_EQ(list_before.get("count"), std::string("2"));
    CHECK(list_before.get("rooms").find("1:lobby:2:waiting") != std::string::npos);
    CHECK(list_before.get("rooms").find("2:office:1:waiting") != std::string::npos);

    CHECK(bob.send(Message{"JOIN_ROOM", {{"room", "2"}}}));
    const Message bob_joined = bob.expect("ROOM_JOINED");
    CHECK_EQ(bob_joined.get("room"), std::string("2"));
    CHECK_EQ(bob_joined.get("name"), std::string("office"));

    // Room capacity is 2, so carol is rejected from the full office room.
    CHECK(carol.send(Message{"JOIN_ROOM", {{"room", "2"}}}));
    const Message full = carol.expect("ERROR");
    CHECK_EQ(full.get("code"), std::string("room_full"));

    CHECK(alice.send(Message{"ROOMS", {}}));
    const Message list_after = alice.expect("ROOM_LIST");
    CHECK_EQ(list_after.get("count"), std::string("2"));
    CHECK(list_after.get("rooms").find("1:lobby:1:waiting") != std::string::npos);
    CHECK(list_after.get("rooms").find("2:office:2:waiting") != std::string::npos);

    // Rounds are isolated per room.
    CHECK(alice.send(Message{"START", {}}));
    const Message office_round_a = alice.expect("ROUND");
    const Message office_round_b = bob.expect("ROUND");
    CHECK_EQ(office_round_a.get("round"), std::string("1"));
    CHECK_EQ(office_round_b.get("round"), std::string("1"));
    CHECK(!carol.recv(150).has_value());

    CHECK(carol.send(Message{"START", {}}));
    const Message lobby_round = carol.expect("ROUND");
    CHECK_EQ(lobby_round.get("round"), std::string("1")); // lobby's own round counter
    CHECK(!alice.recv(100).has_value());
    CHECK(!bob.recv(100).has_value());

    CHECK(alice.send(make_submit(optimal)));
    const Message scored_a = alice.expect("SCORED");
    CHECK_EQ(scored_a.get("score"), std::string("100"));
    CHECK(bob.send(make_submit(optimal)));
    const Message scored_b = bob.expect("SCORED");
    CHECK_EQ(scored_b.get("score"), std::string("100"));
    const Message end_a = alice.expect("ROUND_END");
    const Message end_b = bob.expect("ROUND_END");
    CHECK_EQ(end_a.get("reason"), std::string("all_submitted"));
    CHECK_EQ(end_a.get("winner"), std::string("draw"));
    CHECK(end_b.get("leaderboard").find("alice:100:3") != std::string::npos);
    CHECK(end_b.get("leaderboard").find("bob:100:3") != std::string::npos);

    CHECK(carol.send(make_submit(optimal)));
    const Message scored_c = carol.expect("SCORED");
    CHECK_EQ(scored_c.get("score"), std::string("100"));
    const Message end_c = carol.expect("ROUND_END");
    CHECK_EQ(end_c.get("winner"), std::string("carol"));
    CHECK(end_c.get("leaderboard").find("carol:100:3") != std::string::npos);
    CHECK(!alice.recv(100).has_value());
    CHECK(!bob.recv(100).has_value());

    // Leaving and room capacity after a player leaves.
    CHECK(carol.send(Message{"LEAVE_ROOM", {}}));
    const Message left_c = carol.expect("LEFT_ROOM");
    CHECK_EQ(left_c.get("room"), std::string("1"));
    CHECK(carol.send(Message{"START", {}}));
    const Message no_room = carol.expect("ERROR");
    CHECK_EQ(no_room.get("code"), std::string("not_in_room"));
    CHECK(carol.send(Message{"JOIN_ROOM", {{"room", "2"}}}));
    const Message still_full = carol.expect("ERROR");
    CHECK_EQ(still_full.get("code"), std::string("room_full"));

    CHECK(alice.send(Message{"LEAVE_ROOM", {}}));
    const Message left_a = alice.expect("LEFT_ROOM");
    CHECK_EQ(left_a.get("room"), std::string("2"));
    CHECK(carol.send(Message{"JOIN_ROOM", {{"room", "2"}}}));
    const Message carol_in_office = carol.expect("ROOM_JOINED");
    CHECK_EQ(carol_in_office.get("room"), std::string("2"));

    // Duplicate room names get a unique suffix.
    TestClient dave;
    CHECK(dave.connect_plain(server.port()));
    CHECK(dave.send(make_hello("dave")));
    const Message wd = dave.expect("WELCOME");
    CHECK_EQ(wd.get("room"), std::string("1"));
    CHECK(dave.send(Message{"CREATE_ROOM", {{"name", "office"}}}));
    const Message renamed = dave.expect("ROOM_JOINED");
    CHECK_EQ(renamed.get("name"), std::string("office-1"));

    server.stop();
}

TEST_CASE(arena_round_timer_auto_finishes_round) {
    ArenaConfig config;
    config.port = 0;
    config.heartbeat_timeout_ms = 5000;
    config.round_timeout_ms = 150;
    std::string error;
    ArenaServer server(config);
    CHECK(server.start(&error));

    const Level level = parse_level(default_level_text());
    const std::vector<Allocation> optimal = optimal_allocations(level);

    TestClient alice;
    TestClient bob;
    CHECK(alice.connect_plain(server.port()));
    CHECK(bob.connect_plain(server.port()));
    CHECK(alice.send(make_hello("alice")));
    CHECK(alice.expect("WELCOME").get("name") == "alice");
    CHECK(bob.send(make_hello("bob")));
    CHECK(bob.expect("WELCOME").get("name") == "bob");

    CHECK(alice.send(Message{"START", {}}));
    const Message round_a = alice.expect("ROUND");
    const Message round_b = bob.expect("ROUND");
    CHECK_EQ(round_a.get("timeout_ms"), std::string("150"));
    CHECK_EQ(round_b.get("timeout_ms"), std::string("150"));

    // Nobody submits: both are timed out with score 0 and the round ends.
    const Message scored_a = alice.expect("SCORED", 3000);
    const Message scored_b = bob.expect("SCORED", 3000);
    CHECK_EQ(scored_a.get("valid"), std::string("0"));
    CHECK_EQ(scored_a.get("score"), std::string("0"));
    CHECK_EQ(scored_a.get("errors"), std::string("round timeout"));
    CHECK_EQ(scored_b.get("errors"), std::string("round timeout"));
    const Message end_a = alice.expect("ROUND_END", 3000);
    const Message end_b = bob.expect("ROUND_END", 3000);
    CHECK_EQ(end_a.get("reason"), std::string("timeout"));
    CHECK_EQ(end_a.get("winner"), std::string("draw"));
    CHECK(end_a.get("leaderboard").find("alice:0:0") != std::string::npos);
    CHECK(end_b.get("leaderboard").find("bob:0:0") != std::string::npos);

    // After a timeout round the room is waiting again and can start round 2.
    CHECK(alice.send(Message{"START", {}}));
    const Message round2 = alice.expect("ROUND");
    CHECK_EQ(round2.get("round"), std::string("2"));
    CHECK(bob.expect("ROUND").get("round") == "2");

    CHECK(alice.send(make_submit(optimal)));
    const Message scored2_a = alice.expect("SCORED");
    CHECK_EQ(scored2_a.get("score"), std::string("100"));
    // Bob never submits: after the timer he gets a timeout SCORED, then alice
    // wins with her 100 points.
    const Message scored2_b = bob.expect("SCORED", 3000);
    CHECK_EQ(scored2_b.get("errors"), std::string("round timeout"));
    const Message end2_a = alice.expect("ROUND_END", 3000);
    const Message end2_b = bob.expect("ROUND_END", 3000);
    CHECK_EQ(end2_a.get("reason"), std::string("timeout"));
    CHECK_EQ(end2_a.get("winner"), std::string("alice"));
    CHECK(end2_b.get("leaderboard").find("alice:100:3") != std::string::npos);
    CHECK(end2_b.get("leaderboard").find("bob:0:0") != std::string::npos);

    server.stop();
}

TEST_CASE(arena_tls_round_with_authentication) {
#ifdef PREFIX_HAS_TLS
    ArenaConfig config;
    config.port = 0;
    config.heartbeat_timeout_ms = 5000;
    config.round_timeout_ms = 5000;
    config.tls = true;
    config.tls_cert_file = cert_path("server.pfx");
    config.tls_cert_password = "prefix-dev";
    std::string error;
    CHECK(add_user(config.users, "alice", "wonderland", 1000, &error));

    ArenaServer server(config);
    const bool started = server.start(&error);
    if (!started) {
        std::cout << "TLS arena server start error: " << error << "\n";
    }
    CHECK(started);

    const Level level = parse_level(default_level_text());
    const std::vector<Allocation> optimal = optimal_allocations(level);

    TestClient alice;
    CHECK(alice.connect_tls(server.port()));
    CHECK(alice.send(make_hello("alice", "wrong")));
    const Message failed = alice.expect("ERROR");
    CHECK_EQ(failed.get("code"), std::string("auth_failed"));

    CHECK(alice.send(make_hello("alice", "wonderland")));
    const Message welcome = alice.expect("WELCOME");
    CHECK_EQ(welcome.get("name"), std::string("alice"));

    CHECK(alice.send(Message{"START", {}}));
    const Message round = alice.expect("ROUND");
    CHECK_EQ(round.get("round"), std::string("1"));
    CHECK_EQ(parse_level(round.get("level")).requests.size(), std::size_t{6});

    CHECK(alice.send(make_submit(optimal)));
    const Message scored = alice.expect("SCORED");
    CHECK_EQ(scored.get("valid"), std::string("1"));
    CHECK_EQ(scored.get("score"), std::string("100"));
    const Message end = alice.expect("ROUND_END");
    CHECK_EQ(end.get("winner"), std::string("alice"));

    server.stop();
#else
    std::cout << "TLS not built; skipping TLS arena test\n";
#endif
}
