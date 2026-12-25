#include "prefix/traffic.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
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

void validate_non_negative(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0) {
        throw std::invalid_argument(std::string(name) + " must be finite and non-negative");
    }
}

double sample_exponential(std::mt19937_64& rng, double rate) {
    if (!(rate > 0.0)) {
        return std::numeric_limits<double>::infinity();
    }
    std::exponential_distribution<double> distribution(rate);
    return distribution(rng);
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
    size_dist_ = std::uniform_int_distribution<int>(profile.min_size_bytes, profile.max_size_bytes);

    arrival_model_ = profile.arrival_model;
    mmpp_ = profile.mmpp;
    if (profile.arrival_model == ArrivalModel::Poisson) {
        interval_ = std::exponential_distribution<double>(profile.rate_pps);
    } else {
        if (!std::isfinite(mmpp_.low_rate_pps) || !(mmpp_.low_rate_pps > 0.0) ||
            !std::isfinite(mmpp_.high_rate_pps) || !(mmpp_.high_rate_pps > 0.0)) {
            throw std::invalid_argument("MMPP rates must be positive");
        }
        validate_non_negative(mmpp_.q_low_to_high, "MMPP q_low_to_high");
        validate_non_negative(mmpp_.q_high_to_low, "MMPP q_high_to_low");
        mmpp_low_interval_ = std::exponential_distribution<double>(mmpp_.low_rate_pps);
        mmpp_high_interval_ = std::exponential_distribution<double>(mmpp_.high_rate_pps);
        mmpp_high_ = mmpp_.start_high;
        mmpp_time_to_switch_ = sample_exponential(
            rng_, mmpp_high_ ? mmpp_.q_high_to_low : mmpp_.q_low_to_high);
    }

    if (!profile.flows.empty()) {
        flows_ = profile.flows;
        std::vector<double> flow_weights;
        flow_weights.reserve(flows_.size());
        double sum = 0.0;
        for (const TrafficFlow& flow : flows_) {
            if (!std::isfinite(flow.weight) || flow.weight < 0.0) {
                throw std::invalid_argument("flow weight must be finite and non-negative");
            }
            flow_weights.push_back(flow.weight);
            sum += flow.weight;
        }
        if (!(sum > 0.0)) {
            throw std::invalid_argument("flow weights must sum to a positive value");
        }
        flow_dist_ = std::discrete_distribution<std::size_t>(flow_weights.begin(), flow_weights.end());
        return;
    }

    const std::vector<double> source_weights = collect_weights(profile.sources, "source");
    if (profile.destinations.empty()) {
        throw std::invalid_argument("traffic requires at least one destination");
    }
    std::vector<double> dest_weights;
    dest_weights.reserve(profile.destinations.size());
    switch (profile.destination_model) {
    case DestinationModel::Weighted:
        dest_weights = collect_weights(profile.destinations, "destination");
        break;
    case DestinationModel::Uniform:
        dest_weights.assign(profile.destinations.size(), 1.0);
        break;
    case DestinationModel::Zipf: {
        if (!std::isfinite(profile.zipf_exponent) || profile.zipf_exponent < 0.0) {
            throw std::invalid_argument("Zipf exponent must be finite and non-negative");
        }
        for (std::size_t i = 0; i < profile.destinations.size(); ++i) {
            const double rank = static_cast<double>(i + 1);
            dest_weights.push_back(1.0 / std::pow(rank, profile.zipf_exponent));
        }
        break;
    }
    }

    sources_.reserve(profile.sources.size());
    for (const WeightedNode& entry : profile.sources) {
        sources_.push_back(entry.node);
    }
    destinations_.reserve(profile.destinations.size());
    for (const WeightedNode& entry : profile.destinations) {
        destinations_.push_back(entry.node);
    }

    source_dist_ = std::discrete_distribution<std::size_t>(source_weights.begin(), source_weights.end());
    dest_dist_ = std::discrete_distribution<std::size_t>(dest_weights.begin(), dest_weights.end());
}

double TrafficGenerator::next_interval_seconds() {
    if (arrival_model_ == ArrivalModel::Poisson) {
        return interval_(rng_);
    }
    // CTMC modulation: draw the time to the next arrival in the current state.
    // If the state switches first, advance by the remaining holding time and
    // resample the arrival interval in the new state (memorylessness).
    double elapsed = 0.0;
    for (;;) {
        const double arrival = mmpp_high_ ? mmpp_high_interval_(rng_) : mmpp_low_interval_(rng_);
        if (arrival < mmpp_time_to_switch_) {
            mmpp_time_to_switch_ -= arrival;
            return elapsed + arrival;
        }
        elapsed += mmpp_time_to_switch_;
        mmpp_high_ = !mmpp_high_;
        mmpp_time_to_switch_ = sample_exponential(
            rng_, mmpp_high_ ? mmpp_.q_high_to_low : mmpp_.q_low_to_high);
    }
}

PacketPlan TrafficGenerator::next_packet() {
    if (!flows_.empty()) {
        const std::size_t flow_index = flow_dist_(rng_);
        const TrafficFlow& flow = flows_[flow_index];
        return PacketPlan{flow.src, flow.dst, size_dist_(rng_)};
    }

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
