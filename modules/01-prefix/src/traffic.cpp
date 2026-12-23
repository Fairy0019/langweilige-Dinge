#include "prefix/traffic.hpp"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace prefix {
namespace {

std::vector<double> collect_weights(const std::vector<WeightedNode>& nodes, const char* role) {
    if (nodes.empty()) {
        throw std::invalid_argument(std::string("traffic requires at least one ") + role);
    }
    std::vector<double> weights;
    weights.reserve(nodes.size());
    double sum = 0.0;
    for (const WeightedNode& entry : nodes) {
        if (!std::isfinite(entry.weight) || entry.weight < 0.0) {
            throw std::invalid_argument(std::string("traffic ") + role + " weight must be finite and non-negative");
        }
        weights.push_back(entry.weight);
        sum += entry.weight;
    }
    if (!(sum > 0.0)) {
        throw std::invalid_argument(std::string("traffic ") + role + " weights must sum to a positive value");
    }
    return weights;
}

} // namespace

TrafficGenerator::TrafficGenerator(const TrafficProfile& profile, std::uint64_t seed)
    : rng_(seed) {
    if (!std::isfinite(profile.rate_pps) || !(profile.rate_pps > 0.0)) {
        throw std::invalid_argument("traffic rate must be positive");
    }
    if (profile.min_size_bytes < 1 || profile.max_size_bytes < profile.min_size_bytes) {
        throw std::invalid_argument("invalid packet size range");
    }

    const std::vector<double> source_weights = collect_weights(profile.sources, "source");
    const std::vector<double> dest_weights = collect_weights(profile.destinations, "destination");

    sources_.reserve(profile.sources.size());
    for (const WeightedNode& entry : profile.sources) {
        sources_.push_back(entry.node);
    }
    destinations_.reserve(profile.destinations.size());
    for (const WeightedNode& entry : profile.destinations) {
        destinations_.push_back(entry.node);
    }

    interval_ = std::exponential_distribution<double>(profile.rate_pps);
    source_dist_ = std::discrete_distribution<std::size_t>(source_weights.begin(), source_weights.end());
    dest_dist_ = std::discrete_distribution<std::size_t>(dest_weights.begin(), dest_weights.end());
    size_dist_ = std::uniform_int_distribution<int>(profile.min_size_bytes, profile.max_size_bytes);
}

double TrafficGenerator::next_interval_seconds() {
    return interval_(rng_);
}

PacketPlan TrafficGenerator::next_packet() {
    const std::size_t source_index = source_dist_(rng_);
    std::size_t dest_index = dest_dist_(rng_);
    const int src = sources_[source_index];
    int dst = destinations_[dest_index];

    if (src == dst) {
        bool found = false;
        for (int attempt = 0; attempt < 32; ++attempt) {
            dest_index = dest_dist_(rng_);
            dst = destinations_[dest_index];
            if (dst != src) {
                found = true;
                break;
            }
        }
        if (!found) {
            for (const int candidate : destinations_) {
                if (candidate != src) {
                    dst = candidate;
                    found = true;
                    break;
                }
            }
        }
        if (!found) {
            throw std::runtime_error("traffic source and destination are the same single host");
        }
    }

    return PacketPlan{src, dst, size_dist_(rng_)};
}

} // namespace prefix
