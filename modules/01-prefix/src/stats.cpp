#include "prefix/stats.hpp"

#include "prefix/i18n.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <stdexcept>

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
    case DropReason::AclDenied:
        ++dropped_acl;
        break;
    }
}

std::uint64_t Stats::dropped() const noexcept {
    return dropped_no_route + dropped_ttl + dropped_queue_full + dropped_no_link + dropped_acl;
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
    out << tr("Delivered  : ", "已送达     : ") << stats.delivered << " / " << stats.sent
        << tr(" (", "（") << (stats.delivery_rate() * 100.0) << tr("%)\n", "%）\n");
    out << tr("Dropped    : ", "已丢弃     : ") << stats.dropped()
        << tr(" (no_route=", "（无路由=") << stats.dropped_no_route
        << tr(", ttl_expired=", "，TTL过期=") << stats.dropped_ttl
        << tr(", queue_full=", "，队列满=") << stats.dropped_queue_full
        << tr(", no_link=", "，无链路=") << stats.dropped_no_link
        << tr(", acl_denied=", "，ACL拒绝=") << stats.dropped_acl << tr(")\n", "）\n");
    out << std::setprecision(3);
    out << tr("Latency ms : ", "时延(ms)   : ") << tr("min=", "最小=") << stats.min_latency_ms()
        << tr(" avg=", " 平均=") << stats.avg_latency_ms()
        << tr(" stddev=", " 标准差=") << stats.stddev_latency_ms()
        << " p50=" << stats.percentile_latency_ms(50.0)
        << " p95=" << stats.percentile_latency_ms(95.0)
        << " p99=" << stats.percentile_latency_ms(99.0)
        << tr(" max=", " 最大=") << stats.max_latency_ms() << "\n";
    out << tr("Hops       : avg=", "平均跳数   : ") << stats.avg_hops() << "\n";
    out << tr("NAT        : translations=", "NAT 转换   : 翻译次数=") << stats.nat_translations << "\n";

    const ConfidenceInterval latency_ci = mean_confidence_interval(stats.latencies_ms, 0.95);
    const ProportionInterval delivery_ci = wilson_interval(
        static_cast<std::size_t>(stats.delivered), static_cast<std::size_t>(stats.sent), 0.95);
    out << tr("Latency CI : 95% CI for mean = [", "时延置信区间: 均值 95% 置信区间 = [")
        << latency_ci.low << ", " << latency_ci.high << "] ms (n=" << latency_ci.n << ")\n";
    out << tr("Delivery CI: 95% Wilson CI = [", "送达率置信区间: 95% Wilson 区间 = [")
        << (delivery_ci.low * 100.0) << "%, " << (delivery_ci.high * 100.0) << "%]\n";
    return out.str();
}

double normal_quantile(double p) {
    if (!(p > 0.0 && p < 1.0)) {
        throw std::invalid_argument("normal_quantile requires 0 < p < 1");
    }
    // Peter Acklam's rational approximation (relative error < 1.15e-9).
    static constexpr double a[] = {
        -3.969683028665376e+01, 2.209460984245205e+02, -2.759285104469687e+02,
        1.383577518672690e+02,  -3.066479806614716e+01, 2.506628277459239e+00};
    static constexpr double b[] = {
        -5.447609879822406e+01, 1.615858368580409e+02, -1.556989798598866e+02,
        6.680131188771972e+01,  -1.328068155288572e+01};
    static constexpr double c[] = {
        -7.784894002430293e-03, -3.223964580411365e-01, -2.400758277161838e+00,
        -2.549732539343734e+00, 4.374664141464968e+00,  2.938163982698783e+00};
    static constexpr double d[] = {
        7.784695709041462e-03, 3.224671290700398e-01, 2.445134137142996e+00,
        3.754408661907416e+00};

    constexpr double p_low = 0.02425;
    constexpr double p_high = 1.0 - p_low;

    if (p < p_low) {
        const double q = std::sqrt(-2.0 * std::log(p));
        return (((((c[0] * q + c[1]) * q + c[2]) * q + c[3]) * q + c[4]) * q + c[5]) /
               ((((d[0] * q + d[1]) * q + d[2]) * q + d[3]) * q + 1.0);
    }
    if (p <= p_high) {
        const double q = p - 0.5;
        const double r = q * q;
        return (((((a[0] * r + a[1]) * r + a[2]) * r + a[3]) * r + a[4]) * r + a[5]) * q /
               (((((b[0] * r + b[1]) * r + b[2]) * r + b[3]) * r + b[4]) * r + 1.0);
    }
    const double q = std::sqrt(-2.0 * std::log(1.0 - p));
    return -(((((c[0] * q + c[1]) * q + c[2]) * q + c[3]) * q + c[4]) * q + c[5]) /
           ((((d[0] * q + d[1]) * q + d[2]) * q + d[3]) * q + 1.0);
}

namespace {

void validate_confidence(double confidence) {
    if (!(confidence > 0.0 && confidence < 1.0)) {
        throw std::invalid_argument("confidence must be in (0, 1)");
    }
}

} // namespace

ConfidenceInterval mean_confidence_interval(const std::vector<double>& values, double confidence) {
    validate_confidence(confidence);
    ConfidenceInterval result;
    result.n = values.size();
    result.confidence = confidence;
    if (values.empty()) {
        return result;
    }
    double sum = 0.0;
    for (const double value : values) {
        sum += value;
    }
    result.mean = sum / static_cast<double>(values.size());
    if (values.size() < 2) {
        result.low = result.mean;
        result.high = result.mean;
        return result;
    }
    double sum_sq = 0.0;
    for (const double value : values) {
        const double diff = value - result.mean;
        sum_sq += diff * diff;
    }
    result.stddev = std::sqrt(sum_sq / static_cast<double>(values.size() - 1));
    const double z = normal_quantile(0.5 + confidence / 2.0);
    result.half_width = z * result.stddev / std::sqrt(static_cast<double>(values.size()));
    result.low = result.mean - result.half_width;
    result.high = result.mean + result.half_width;
    return result;
}

ProportionInterval wilson_interval(std::size_t successes, std::size_t trials, double confidence) {
    validate_confidence(confidence);
    if (successes > trials) {
        throw std::invalid_argument("successes must not exceed trials");
    }
    ProportionInterval result;
    result.trials = trials;
    result.successes = successes;
    result.confidence = confidence;
    if (trials == 0) {
        result.low = 0.0;
        result.high = 1.0;
        return result;
    }
    const double n = static_cast<double>(trials);
    const double p = static_cast<double>(successes) / n;
    result.proportion = p;
    const double z = normal_quantile(0.5 + confidence / 2.0);
    const double z2 = z * z;
    const double denominator = 1.0 + z2 / n;
    const double center = (p + z2 / (2.0 * n)) / denominator;
    const double margin = z * std::sqrt(p * (1.0 - p) / n + z2 / (4.0 * n * n)) / denominator;
    result.low = std::max(0.0, center - margin);
    result.high = std::min(1.0, center + margin);
    return result;
}

namespace {

double gamma_p_series(double a, double x) {
    double ap = a;
    double sum = 1.0 / a;
    double delta = sum;
    for (int n = 1; n <= 1000; ++n) {
        ap += 1.0;
        delta *= x / ap;
        sum += delta;
        if (std::fabs(delta) < std::fabs(sum) * 1e-15) {
            break;
        }
    }
    return sum * std::exp(-x + a * std::log(x) - std::lgamma(a));
}

double gamma_q_continued_fraction(double a, double x) {
    constexpr double tiny = 1e-300;
    double b = x + 1.0 - a;
    double c = 1.0 / tiny;
    double d = 1.0 / b;
    double h = d;
    for (int i = 1; i <= 1000; ++i) {
        const double an = -static_cast<double>(i) * (static_cast<double>(i) - a);
        b += 2.0;
        d = an * d + b;
        if (std::fabs(d) < tiny) {
            d = tiny;
        }
        c = b + an / c;
        if (std::fabs(c) < tiny) {
            c = tiny;
        }
        d = 1.0 / d;
        const double delta = d * c;
        h *= delta;
        if (std::fabs(delta - 1.0) < 1e-15) {
            break;
        }
    }
    return std::exp(-x + a * std::log(x) - std::lgamma(a)) * h;
}

double regularized_gamma_q(double a, double x) {
    if (x <= 0.0) {
        return 1.0;
    }
    if (x < a + 1.0) {
        return 1.0 - gamma_p_series(a, x);
    }
    return gamma_q_continued_fraction(a, x);
}

} // namespace

double chi_square_p_value(double statistic, std::size_t degrees_of_freedom) {
    if (degrees_of_freedom == 0) {
        throw std::invalid_argument("chi-square degrees of freedom must be positive");
    }
    if (!std::isfinite(statistic) || statistic < 0.0) {
        throw std::invalid_argument("chi-square statistic must be finite and non-negative");
    }
    if (statistic == 0.0) {
        return 1.0;
    }
    return regularized_gamma_q(static_cast<double>(degrees_of_freedom) / 2.0, statistic / 2.0);
}

ChiSquareResult chi_square_uniform(const std::vector<std::uint64_t>& counts) {
    if (counts.size() < 2) {
        throw std::invalid_argument("chi-square test requires at least two bins");
    }
    std::uint64_t total = 0;
    for (const std::uint64_t count : counts) {
        total += count;
    }
    if (total == 0) {
        throw std::invalid_argument("chi-square test requires at least one observation");
    }
    const double expected = static_cast<double>(total) / static_cast<double>(counts.size());
    double statistic = 0.0;
    for (const std::uint64_t count : counts) {
        const double diff = static_cast<double>(count) - expected;
        statistic += (diff * diff) / expected;
    }
    ChiSquareResult result;
    result.statistic = statistic;
    result.degrees_of_freedom = counts.size() - 1;
    result.p_value = chi_square_p_value(statistic, result.degrees_of_freedom);
    result.uniform_at_5pct = result.p_value >= 0.05;
    return result;
}

} // namespace prefix
