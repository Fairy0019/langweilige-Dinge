#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace prefix {

enum class DropReason { NoRoute, TtlExpired, QueueFull, NoLink, AclDenied };

struct Stats {
    std::uint64_t sent = 0;
    std::uint64_t delivered = 0;
    std::uint64_t dropped_no_route = 0;
    std::uint64_t dropped_ttl = 0;
    std::uint64_t dropped_queue_full = 0;
    std::uint64_t dropped_no_link = 0;
    std::uint64_t dropped_acl = 0;
    std::uint64_t nat_translations = 0;
    std::uint64_t total_hops = 0;
    std::vector<double> latencies_ms;

    void record_delivery(double latency_ms, int hops);
    void record_drop(DropReason reason);

    [[nodiscard]] std::uint64_t dropped() const noexcept;
    [[nodiscard]] double delivery_rate() const noexcept;
    [[nodiscard]] double avg_latency_ms() const noexcept;
    [[nodiscard]] double stddev_latency_ms() const noexcept;
    [[nodiscard]] double min_latency_ms() const noexcept;
    [[nodiscard]] double max_latency_ms() const noexcept;
    // Nearest-rank percentile, percentile in [0, 100].
    [[nodiscard]] double percentile_latency_ms(double percentile) const;
    [[nodiscard]] double avg_hops() const noexcept;
};

std::string format_stats(const Stats& stats);

// Standard normal inverse CDF (Acklam's rational approximation).
// Throws std::invalid_argument unless 0 < p < 1.
double normal_quantile(double p);

struct ConfidenceInterval {
    std::size_t n = 0;
    double mean = 0.0;
    double stddev = 0.0; // sample standard deviation (n - 1 denominator)
    double half_width = 0.0;
    double low = 0.0;
    double high = 0.0;
    double confidence = 0.95;
};

// Normal-approximation confidence interval for the mean:
// mean +/- z * s / sqrt(n). Uses the sample standard deviation.
ConfidenceInterval mean_confidence_interval(const std::vector<double>& values, double confidence = 0.95);

struct ProportionInterval {
    std::size_t trials = 0;
    std::size_t successes = 0;
    double proportion = 0.0;
    double low = 0.0;
    double high = 0.0;
    double confidence = 0.95;
};

// Wilson score interval for a binomial proportion. With trials == 0 it
// returns [0, 1]. Throws std::invalid_argument if successes > trials.
ProportionInterval wilson_interval(std::size_t successes, std::size_t trials, double confidence = 0.95);

// Survival function P(X >= statistic) for a chi-square distribution with df
// degrees of freedom, computed via the regularized upper incomplete gamma Q.
double chi_square_p_value(double statistic, std::size_t degrees_of_freedom);

struct ChiSquareResult {
    double statistic = 0.0;
    std::size_t degrees_of_freedom = 0;
    double p_value = 1.0;
    bool uniform_at_5pct = true;
};

// Pearson chi-square goodness-of-fit test of observed bin counts against a
// uniform distribution. Requires at least two bins and a positive total.
ChiSquareResult chi_square_uniform(const std::vector<std::uint64_t>& counts);

} // namespace prefix
