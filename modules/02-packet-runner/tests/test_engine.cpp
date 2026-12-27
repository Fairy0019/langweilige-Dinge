#include "test_framework.hpp"

#include "packet_runner/engine.hpp"
#include "packet_runner/network.hpp"

#include <cstdint>
#include <stdexcept>
#include <vector>

using namespace packet_runner;

namespace {

Network make_linear_network(double loss_on_r1_r2 = 0.0, double congestion_on_r1_r2 = 0.0) {
    Network network;
    network.layers = 1;
    network.source = 0;
    network.destination = 3;

    network.nodes = {
        Node{0, "src", NodeKind::Host, 0x0A000001u, 0},
        Node{1, "r1", NodeKind::Router, 0x0A000101u, 1},
        Node{2, "r2", NodeKind::Router, 0x0A000201u, 2},
        Node{3, "dst", NodeKind::Host, 0x0A00030Au, 2},
    };
    network.destination_ip = 0x0A00030Au;
    network.destination_prefix = make_prefix(network.destination_ip, 24);
    network.edges = {
        Edge{0, 0, 1, 0.0, 0.0},
        Edge{1, 1, 2, loss_on_r1_r2, congestion_on_r1_r2},
        Edge{2, 2, 3, 0.0, 0.0},
    };
    network.adjacency = {{1}, {0, 2}, {1, 3}, {2}};
    network.best_next = {1, 2, 3, -1};
    network.routing_tables.resize(4);
    network.routing_tables[1].insert(network.destination_prefix, 2);
    network.routing_tables[1].insert(make_prefix(0u, 0), 2);
    network.routing_tables[2].insert(network.destination_prefix, 3);
    network.routing_tables[2].insert(make_prefix(0u, 0), 3);
    return network;
}

template <class Function>
bool throws_invalid_argument(Function&& function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

} // namespace

TEST_CASE(run_moves_costs_ttl_and_scores_delivery) {
    const Network network = make_linear_network();
    Run run(network, 7, 12);
    CHECK(run.current() == 0);
    CHECK_EQ(run.ttl(), 12);
    CHECK(run.status() == RunStatus::InProgress);
    CHECK_EQ(run.recommended_next_hop(), 1);

    MoveOutcome outcome = run.move_to(1);
    CHECK(outcome.moved);
    CHECK_EQ(outcome.ttl_before, 12);
    CHECK_EQ(outcome.ttl_after, 11);
    CHECK_EQ(run.hops(), 1);
    CHECK(run.events().empty());

    // Not a neighbour: rejected without side effects.
    outcome = run.move_to(3);
    CHECK(!outcome.moved);
    CHECK_EQ(run.ttl(), 11);
    CHECK_EQ(run.current(), 1);

    CHECK(run.move_recommended().moved); // r1 -> r2
    CHECK_EQ(run.current(), 2);
    CHECK_EQ(run.ttl(), 10);

    outcome = run.move_recommended(); // r2 -> dst
    CHECK(outcome.moved);
    CHECK(outcome.status == RunStatus::Delivered);
    CHECK(run.status() == RunStatus::Delivered);
    CHECK(run.finished());
    CHECK_EQ(run.ttl(), 9);
    CHECK_EQ(run.hops(), 3);
    CHECK_EQ(run.path().size(), std::size_t{4});
    CHECK_EQ(run.path().front(), 0);
    CHECK_EQ(run.path().back(), 3);
    CHECK_EQ(run.score(), 100 + 10 * 9 - 2 * 3);
    CHECK(!run.move_to(3).moved); // already finished
}

TEST_CASE(packet_loss_event_ends_the_run) {
    const Network network = make_linear_network(1.0, 0.0);
    Run run(network, 1, 12);
    CHECK(run.move_recommended().moved); // src -> r1
    const MoveOutcome outcome = run.move_recommended(); // r1 -> r2, loss prob 1.0
    CHECK(outcome.moved);
    CHECK(outcome.lost);
    CHECK(outcome.status == RunStatus::LostPacket);
    CHECK(run.status() == RunStatus::LostPacket);
    CHECK(run.finished());
    CHECK_EQ(run.events().size(), std::size_t{1});
    CHECK(run.events()[0].kind == EventKind::PacketLoss);
    CHECK_EQ(run.events()[0].hop, 2);
    CHECK_EQ(run.ttl(), 10);
    CHECK_EQ(run.score(), 0);
}

TEST_CASE(congestion_costs_extra_ttl_and_can_expire_ttl) {
    const Network network = make_linear_network(0.0, 1.0);
    Run run(network, 1, 12);
    CHECK(run.move_recommended().moved); // src -> r1: TTL 11
    const MoveOutcome congested = run.move_recommended(); // r1 -> r2: base -1, congestion -1
    CHECK(congested.moved);
    CHECK(congested.congestion);
    CHECK(!congested.lost);
    CHECK_EQ(congested.ttl_before, 11);
    CHECK_EQ(congested.ttl_after, 9);
    CHECK(run.status() == RunStatus::InProgress);
    CHECK_EQ(run.events().size(), std::size_t{1});
    CHECK(run.events()[0].kind == EventKind::Congestion);

    // Only 2 TTL: first hop leaves 1, second hop base cost + congestion hits 0.
    Run short_run(network, 1, 2);
    CHECK(short_run.move_recommended().moved);
    const MoveOutcome expired = short_run.move_recommended();
    CHECK(expired.moved);
    CHECK(expired.congestion);
    CHECK(expired.status == RunStatus::TtlExpired);
    CHECK(short_run.status() == RunStatus::TtlExpired);
    CHECK_EQ(short_run.ttl(), 0);
    CHECK_EQ(short_run.score(), 0);
}

TEST_CASE(move_recommended_follows_routing_table_on_generated_network) {
    const Network network = generate_network(NetworkOptions{4, 2, 42});
    for (std::uint64_t seed = 1; seed <= 50; ++seed) {
        const Run run = play_recommended(network, seed, 12);
        CHECK(run.finished());
        CHECK(run.status() == RunStatus::Delivered || run.status() == RunStatus::LostPacket ||
              run.status() == RunStatus::TtlExpired);
        CHECK(run.path().front() == network.source);
        if (run.status() == RunStatus::Delivered) {
            CHECK_EQ(run.path().back(), network.destination);
            CHECK(run.ttl() > 0);
            CHECK(run.score() > 0);
        }
    }
    const Run first = play_recommended(network, 123, 12);
    const Run second = play_recommended(network, 123, 12);
    CHECK(first.status() == second.status());
    CHECK_EQ(first.ttl(), second.ttl());
    CHECK_EQ(first.hops(), second.hops());
    CHECK(first.path() == second.path());
    CHECK_EQ(first.events().size(), second.events().size());
    for (std::size_t i = 0; i < first.events().size(); ++i) {
        CHECK(first.events()[i].kind == second.events()[i].kind);
        CHECK_EQ(first.events()[i].ttl_after, second.events()[i].ttl_after);
    }
}

TEST_CASE(monte_carlo_summary_is_consistent_and_reproducible) {
    const Network network = generate_network(NetworkOptions{4, 2, 42});
    const SimulationSummary summary = simulate_recommended(network, 2000, 42, 12);
    CHECK_EQ(summary.runs, 2000);
    CHECK_EQ(summary.delivered + summary.lost_packet + summary.ttl_expired, summary.runs);
    CHECK_EQ(summary.lost_packet, static_cast<int>(summary.packet_loss_events));
    CHECK(summary.delivered > 0);
    CHECK(summary.delivery_rate() > 0.0 && summary.delivery_rate() < 1.0);
    CHECK(summary.avg_hops_delivered() >= 5.0);
    CHECK(summary.avg_remaining_ttl() > 0.0);

    const SimulationSummary again = simulate_recommended(network, 2000, 42, 12);
    CHECK_EQ(summary.delivered, again.delivered);
    CHECK_EQ(summary.lost_packet, again.lost_packet);
    CHECK_EQ(summary.ttl_expired, again.ttl_expired);
    CHECK_EQ(summary.congestion_events, again.congestion_events);
    CHECK_EQ(summary.packet_loss_events, again.packet_loss_events);
    CHECK_EQ(summary.delivered_hops, again.delivered_hops);

    CHECK(throws_invalid_argument([&] { (void)simulate_recommended(network, 0, 1, 12); }));
    CHECK(throws_invalid_argument([&] { (void)Run(network, 1, 0); }));
    CHECK(throws_invalid_argument([&] { (void)Run(network, 1, 1001); }));
    Network broken = network;
    broken.destination = -1;
    CHECK(throws_invalid_argument([&] { (void)Run(broken, 1, 12); }));
}
