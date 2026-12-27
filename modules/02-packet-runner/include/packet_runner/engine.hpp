#pragma once

#include "packet_runner/network.hpp"

#include <cstdint>
#include <random>
#include <vector>

namespace packet_runner {

enum class RunStatus { InProgress, Delivered, LostPacket, TtlExpired };
enum class EventKind { Congestion, PacketLoss };

struct RunEvent {
    int hop = 0;
    int from = -1;
    int to = -1;
    EventKind kind = EventKind::Congestion;
    int ttl_after = 0;
};

struct MoveOutcome {
    bool moved = false;      // false if not a neighbour / run already finished
    bool congestion = false; // link congestion happened on this hop
    bool lost = false;       // packet loss happened on this hop
    int ttl_before = 0;
    int ttl_after = 0;
    int hop = 0;
    int from = -1;
    int to = -1;
    RunStatus status = RunStatus::InProgress;
};

// One roguelike run: you are a packet moving from network.source to
// network.destination. Every hop costs 1 TTL; traversed links may trigger
// congestion (extra -1 TTL) or packet loss (immediate failure).
class Run {
public:
    Run(const Network& network, std::uint64_t seed, int initial_ttl = 12);

    [[nodiscard]] const Network& network() const noexcept { return *network_; }
    [[nodiscard]] int current() const noexcept { return current_; }
    [[nodiscard]] int ttl() const noexcept { return ttl_; }
    [[nodiscard]] int initial_ttl() const noexcept { return initial_ttl_; }
    [[nodiscard]] int hops() const noexcept { return hops_; }
    [[nodiscard]] RunStatus status() const noexcept { return status_; }
    [[nodiscard]] bool finished() const noexcept { return status_ != RunStatus::InProgress; }
    [[nodiscard]] const std::vector<int>& path() const noexcept { return path_; }
    [[nodiscard]] const std::vector<RunEvent>& events() const noexcept { return events_; }
    [[nodiscard]] int recommended_next_hop() const { return network_->recommended_next_hop(current_); }

    MoveOutcome move_to(int next_node);
    MoveOutcome move_recommended();

    // Win: 100 + 10 * remaining TTL - 2 * hops (clamped at 0). Loss: 0.
    [[nodiscard]] int score() const noexcept;

private:
    const Network* network_;
    std::mt19937_64 rng_;
    int current_ = 0;
    int ttl_ = 0;
    int initial_ttl_ = 0;
    int hops_ = 0;
    RunStatus status_ = RunStatus::InProgress;
    std::vector<int> path_;
    std::vector<RunEvent> events_;
};

// Plays until delivered / lost / TTL expired by always taking the LPM route.
Run play_recommended(const Network& network, std::uint64_t seed, int initial_ttl = 12);

struct SimulationSummary {
    int runs = 0;
    int delivered = 0;
    int lost_packet = 0;
    int ttl_expired = 0;
    std::uint64_t total_hops = 0;
    std::uint64_t delivered_hops = 0;
    std::uint64_t remaining_ttl_sum = 0; // delivered runs only
    std::uint64_t congestion_events = 0;
    std::uint64_t packet_loss_events = 0;

    [[nodiscard]] double delivery_rate() const noexcept;
    [[nodiscard]] double avg_hops_delivered() const noexcept;
    [[nodiscard]] double avg_remaining_ttl() const noexcept;
};

// Monte Carlo: runs independent games following the routing table.
SimulationSummary simulate_recommended(const Network& network, int runs, std::uint64_t base_seed,
                                       int initial_ttl = 12);

const char* status_name(RunStatus status);

} // namespace packet_runner
