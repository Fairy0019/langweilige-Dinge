#include "prefix/stats.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace prefix {

void Stats::record_delivery(double latency_ms, int hops) {
    ++delivered;
    total_hops += static_cast<std::uint64_t>(hops);
    latencies_ms.push_back(latency_ms);
}

void Stats::record_drop(DropReason reason) {
    switch (reason) {
    case DropReason::NoRoute:
        ++dropped_no_route;
        break;
    case DropReason::TtlExpired:
        ++dropped_ttl;
        break;
    case DropReason::QueueFull:
        ++dropped_queue_full;
        break;
    case DropReason::NoLink:
        ++dropped_no_link;
        break;
    }
}

std::uint64_t Stats::dropped() const noexcept {
    return dropped_no_route + dropped_ttl + dropped_queue_full + dropped_no_link;
}

double Stats::delivery_rate() const noexcept {
    if (sent == 0) {
        return 0.0;
    }
    return static_cast<double>(delivered) / static_cast<double>(sent);
}

double Stats::avg_latency_ms() const noexcept {
    if (latencies_ms.empty()) {
        return 0.0;
    }
    double sum = 0.0;
    for (const double value : latencies_ms) {
        sum += value;
    }
    return sum / static_cast<double>(latencies_ms.size());
}

double Stats::stddev_latency_ms() const noexcept {
    if (latencies_ms.size() < 2) {
        return 0.0;
    }
    const double mean = avg_latency_ms();
    double sum_sq = 0.0;
    for (const double value : latencies_ms) {
        const double diff = value - mean;
        sum_sq += diff * diff;
    }
    return std::sqrt(sum_sq / static_cast<double>(latencies_ms.size()));
}

double Stats::min_latency_ms() const noexcept {
    if (latencies_ms.empty()) {
        return 0.0;
    }
    return *std::min_element(latencies_ms.begin(), latencies_ms.end());
}

double Stats::max_latency_ms() const noexcept {
    if (latencies_ms.empty()) {
        return 0.0;
    }
    return *std::max_element(latencies_ms.begin(), latencies_ms.end());
}

double Stats::percentile_latency_ms(double percentile) const {
    if (latencies_ms.empty()) {
        return 0.0;
    }
    const double clamped = std::clamp(percentile, 0.0, 100.0);
    std::vector<double> sorted = latencies_ms;
    std::sort(sorted.begin(), sorted.end());
    const double rank = std::ceil(clamped / 100.0 * static_cast<double>(sorted.size()));
    std::size_t index = 0;
    if (rank > 1.0) {
        index = static_cast<std::size_t>(rank) - 1;
    }
    if (index >= sorted.size()) {
        index = sorted.size() - 1;
    }
    return sorted[index];
}

double Stats::avg_hops() const noexcept {
    if (delivered == 0) {
        return 0.0;
    }
    return static_cast<double>(total_hops) / static_cast<double>(delivered);
}

std::string format_stats(const Stats& stats) {
    std::ostringstream out;
    out << std::fixed;
    out << std::setprecision(2);
    out << "Delivered  : " << stats.delivered << " / " << stats.sent
        << " (" << (stats.delivery_rate() * 100.0) << "%)\n";
    out << "Dropped    : " << stats.dropped()
        << " (no_route=" << stats.dropped_no_route
        << ", ttl_expired=" << stats.dropped_ttl
        << ", queue_full=" << stats.dropped_queue_full
        << ", no_link=" << stats.dropped_no_link << ")\n";
    out << std::setprecision(3);
    out << "Latency ms : min=" << stats.min_latency_ms()
        << " avg=" << stats.avg_latency_ms()
        << " stddev=" << stats.stddev_latency_ms()
        << " p50=" << stats.percentile_latency_ms(50.0)
        << " p95=" << stats.percentile_latency_ms(95.0)
        << " p99=" << stats.percentile_latency_ms(99.0)
        << " max=" << stats.max_latency_ms() << "\n";
    out << "Hops       : avg=" << stats.avg_hops() << "\n";
    return out.str();
}

} // namespace prefix
