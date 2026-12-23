#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace prefix {

enum class DropReason { NoRoute, TtlExpired, QueueFull, NoLink };

struct Stats {
    std::uint64_t sent = 0;
    std::uint64_t delivered = 0;
    std::uint64_t dropped_no_route = 0;
    std::uint64_t dropped_ttl = 0;
    std::uint64_t dropped_queue_full = 0;
    std::uint64_t dropped_no_link = 0;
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

} // namespace prefix
