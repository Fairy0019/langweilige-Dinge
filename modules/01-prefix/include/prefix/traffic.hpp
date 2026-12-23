#pragma once

#include <cstdint>
#include <random>
#include <vector>

namespace prefix {

struct WeightedNode {
    int node = -1;
    double weight = 1.0;
};

struct TrafficProfile {
    double rate_pps = 100.0; // Poisson arrival rate (packets per second)
    std::vector<WeightedNode> sources;
    std::vector<WeightedNode> destinations;
    int min_size_bytes = 512;
    int max_size_bytes = 1500;
};

struct PacketPlan {
    int src = -1;
    int dst = -1;
    int size_bytes = 0;
};

// Generates a Poisson arrival process with weighted sources/destinations and
// uniformly distributed packet sizes. All randomness comes from one seeded
// std::mt19937_64, so a run is fully reproducible.
class TrafficGenerator {
public:
    TrafficGenerator(const TrafficProfile& profile, std::uint64_t seed);

    [[nodiscard]] double next_interval_seconds();
    [[nodiscard]] PacketPlan next_packet();

private:
    std::mt19937_64 rng_;
    std::exponential_distribution<double> interval_;
    std::discrete_distribution<std::size_t> source_dist_;
    std::discrete_distribution<std::size_t> dest_dist_;
    std::uniform_int_distribution<int> size_dist_;
    std::vector<int> sources_;
    std::vector<int> destinations_;
};

} // namespace prefix
