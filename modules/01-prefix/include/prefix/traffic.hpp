#pragma once

#include <cstdint>
#include <random>
#include <vector>

namespace prefix {

struct WeightedNode {
    int node = -1;
    double weight = 1.0;
};

struct TrafficFlow {
    int src = -1;
    int dst = -1;
    double weight = 1.0;
};

enum class DestinationModel { Weighted, Uniform, Zipf };
enum class ArrivalModel { Poisson, MarkovModulatedPoisson };

// Two-state continuous-time Markov-modulated Poisson process (MMPP).
// The state is a CTMC with transition rates q_low_to_high and q_high_to_low
// (per second); while in a state, arrivals follow a Poisson process at that
// state's rate. Stationary high-state time fraction:
//   pi_high = q_low_to_high / (q_low_to_high + q_high_to_low)
// Long-run average arrival rate: pi_low * low_rate + pi_high * high_rate.
struct MmppConfig {
    double low_rate_pps = 50.0;
    double high_rate_pps = 500.0;
    double q_low_to_high = 0.2;  // transitions per second
    double q_high_to_low = 0.8;  // transitions per second
    bool start_high = false;
};

struct TrafficProfile {
    double rate_pps = 100.0; // Poisson arrival rate (packets per second)
    std::vector<WeightedNode> sources;
    std::vector<WeightedNode> destinations;
    // Optional explicit flow matrix. When non-empty, each packet samples one
    // flow directly and sources/destinations weights are ignored.
    std::vector<TrafficFlow> flows;
    int min_size_bytes = 512;
    int max_size_bytes = 1500;
    DestinationModel destination_model = DestinationModel::Weighted;
    double zipf_exponent = 1.0; // only used when destination_model == Zipf
    ArrivalModel arrival_model = ArrivalModel::Poisson;
    MmppConfig mmpp;
};

struct PacketPlan {
    int src = -1;
    int dst = -1;
    int size_bytes = 0;
};

// Generates the packet stream. All randomness comes from one seeded
// std::mt19937_64, so a run is fully reproducible.
class TrafficGenerator {
public:
    TrafficGenerator(const TrafficProfile& profile, std::uint64_t seed);

    [[nodiscard]] double next_interval_seconds();
    [[nodiscard]] PacketPlan next_packet();

private:
    std::mt19937_64 rng_;
    std::exponential_distribution<double> interval_;
    std::exponential_distribution<double> mmpp_low_interval_;
    std::exponential_distribution<double> mmpp_high_interval_;
    std::discrete_distribution<std::size_t> source_dist_;
    std::discrete_distribution<std::size_t> dest_dist_;
    std::discrete_distribution<std::size_t> flow_dist_;
    std::uniform_int_distribution<int> size_dist_;
    std::vector<int> sources_;
    std::vector<int> destinations_;
    std::vector<TrafficFlow> flows_;
    ArrivalModel arrival_model_ = ArrivalModel::Poisson;
    MmppConfig mmpp_;
    bool mmpp_high_ = false;
    double mmpp_time_to_switch_ = 0.0;
};

} // namespace prefix
