#include "packet_runner/engine.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

namespace packet_runner {

Run::Run(const Network& network, std::uint64_t seed, int initial_ttl)
    : network_(&network), rng_(seed), current_(network.source), ttl_(initial_ttl),
      initial_ttl_(initial_ttl) {
    if (network.nodes.empty() || network.source < 0 || network.source >= static_cast<int>(network.nodes.size()) ||
        network.destination < 0 || network.destination >= static_cast<int>(network.nodes.size())) {
        throw std::invalid_argument("invalid network endpoints");
    }
    if (initial_ttl <= 0 || initial_ttl > 1000) {
        throw std::invalid_argument("initial_ttl must be in [1, 1000]");
    }
    path_.push_back(current_);
}

MoveOutcome Run::move_to(int next_node) {
    MoveOutcome outcome;
    outcome.ttl_before = ttl_;
    outcome.ttl_after = ttl_;
    outcome.hop = hops_;
    outcome.from = current_;
    outcome.to = next_node;
    outcome.status = status_;
    if (finished() || next_node < 0 || next_node >= static_cast<int>(network_->nodes.size())) {
        return outcome;
    }
    const std::vector<int> neighbours = network_->neighbors(current_);
    if (std::find(neighbours.begin(), neighbours.end(), next_node) == neighbours.end()) {
        return outcome;
    }
    const Edge* edge = network_->find_edge(current_, next_node);
    if (edge == nullptr) {
        return outcome;
    }

    outcome.moved = true;
    outcome.from = current_;
    outcome.to = next_node;
    current_ = next_node;
    path_.push_back(next_node);
    ++hops_;
    --ttl_; // base hop cost

    std::uniform_real_distribution<double> uniform(0.0, 1.0);

    // 1) random packet loss
    if (uniform(rng_) < edge->loss_prob) {
        outcome.lost = true;
        if (ttl_ < 0) {
            ttl_ = 0;
        }
        status_ = RunStatus::LostPacket;
        events_.push_back(RunEvent{hops_, outcome.from, outcome.to, EventKind::PacketLoss, ttl_});
        outcome.hop = hops_;
        outcome.ttl_after = ttl_;
        outcome.status = status_;
        return outcome;
    }

    // 2) link congestion: extra TTL cost
    if (uniform(rng_) < edge->congestion_prob) {
        outcome.congestion = true;
        --ttl_;
        if (ttl_ < 0) {
            ttl_ = 0;
        }
        events_.push_back(RunEvent{hops_, outcome.from, outcome.to, EventKind::Congestion, ttl_});
    }

    outcome.hop = hops_;
    outcome.ttl_after = ttl_;

    if (ttl_ <= 0) {
        status_ = RunStatus::TtlExpired;
    } else if (current_ == network_->destination) {
        status_ = RunStatus::Delivered;
    }
    outcome.status = status_;
    return outcome;
}

MoveOutcome Run::move_recommended() {
    if (finished()) {
        MoveOutcome outcome;
        outcome.ttl_before = ttl_;
        outcome.ttl_after = ttl_;
        outcome.status = status_;
        return outcome;
    }
    const int next = recommended_next_hop();
    if (next < 0) {
        MoveOutcome outcome;
        outcome.ttl_before = ttl_;
        outcome.ttl_after = ttl_;
        outcome.status = status_;
        return outcome;
    }
    return move_to(next);
}

int Run::score() const noexcept {
    if (status_ != RunStatus::Delivered) {
        return 0;
    }
    const int raw = 100 + 10 * ttl_ - 2 * hops_;
    return std::max(0, raw);
}

Run play_recommended(const Network& network, std::uint64_t seed, int initial_ttl) {
    Run run(network, seed, initial_ttl);
    for (int guard = 0; guard < 1000 && !run.finished(); ++guard) {
        const MoveOutcome outcome = run.move_recommended();
        if (!outcome.moved) {
            break;
        }
    }
    return run;
}

double SimulationSummary::delivery_rate() const noexcept {
    return runs > 0 ? static_cast<double>(delivered) / static_cast<double>(runs) : 0.0;
}

double SimulationSummary::avg_hops_delivered() const noexcept {
    return delivered > 0 ? static_cast<double>(delivered_hops) / static_cast<double>(delivered) : 0.0;
}

double SimulationSummary::avg_remaining_ttl() const noexcept {
    return delivered > 0 ? static_cast<double>(remaining_ttl_sum) / static_cast<double>(delivered) : 0.0;
}

SimulationSummary simulate_recommended(const Network& network, int runs, std::uint64_t base_seed,
                                       int initial_ttl) {
    if (runs <= 0) {
        throw std::invalid_argument("runs must be positive");
    }
    SimulationSummary summary;
    summary.runs = runs;
    constexpr std::uint64_t kSeedStride = 0x9E3779B97F4A7C15ULL;
    for (int i = 0; i < runs; ++i) {
        const std::uint64_t run_seed = base_seed + static_cast<std::uint64_t>(i) * kSeedStride;
        const Run run = play_recommended(network, run_seed, initial_ttl);
        summary.total_hops += static_cast<std::uint64_t>(run.hops());
        switch (run.status()) {
        case RunStatus::Delivered:
            ++summary.delivered;
            summary.delivered_hops += static_cast<std::uint64_t>(run.hops());
            summary.remaining_ttl_sum += static_cast<std::uint64_t>(run.ttl());
            break;
        case RunStatus::LostPacket:
            ++summary.lost_packet;
            break;
        case RunStatus::TtlExpired:
            ++summary.ttl_expired;
            break;
        case RunStatus::InProgress:
            break;
        }
        for (const RunEvent& event : run.events()) {
            if (event.kind == EventKind::Congestion) {
                ++summary.congestion_events;
            } else if (event.kind == EventKind::PacketLoss) {
                ++summary.packet_loss_events;
            }
        }
    }
    return summary;
}

const char* status_name(RunStatus status) {
    switch (status) {
    case RunStatus::InProgress:
        return "in_progress";
    case RunStatus::Delivered:
        return "delivered";
    case RunStatus::LostPacket:
        return "lost_packet";
    case RunStatus::TtlExpired:
        return "ttl_expired";
    }
    return "unknown";
}

} // namespace packet_runner
