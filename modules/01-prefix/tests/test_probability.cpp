#include "test_framework.hpp"

#include "prefix/stats.hpp"
#include "prefix/traffic.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace prefix;

namespace {

template <class Function>
bool throws_invalid_argument(Function&& function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

} // namespace

TEST_CASE(normal_quantile_matches_known_values) {
    CHECK_NEAR(normal_quantile(0.5), 0.0, 1e-12);
    CHECK_NEAR(normal_quantile(0.975), 1.959963984540054, 1e-6);
    CHECK_NEAR(normal_quantile(0.995), 2.5758293035489004, 1e-6);
    CHECK_NEAR(normal_quantile(0.95), 1.6448536269514722, 1e-6);
    CHECK_NEAR(normal_quantile(0.025), -1.959963984540054, 1e-6);
    CHECK_NEAR(normal_quantile(0.001), -3.090232306167813, 1e-5);

    CHECK(throws_invalid_argument([] { (void)normal_quantile(0.0); }));
    CHECK(throws_invalid_argument([] { (void)normal_quantile(1.0); }));
    CHECK(throws_invalid_argument([] { (void)normal_quantile(-0.1); }));
    CHECK(throws_invalid_argument([] { (void)normal_quantile(1.1); }));
}

TEST_CASE(mean_confidence_interval_and_wilson_interval) {
    const ConfidenceInterval ci = mean_confidence_interval({10.0, 12.0, 14.0, 16.0, 18.0}, 0.95);
    CHECK_EQ(ci.n, std::size_t{5});
    CHECK_NEAR(ci.mean, 14.0, 1e-12);
    CHECK_NEAR(ci.stddev, std::sqrt(10.0), 1e-12);
    CHECK_NEAR(ci.half_width, 1.959963984540054 * std::sqrt(10.0) / std::sqrt(5.0), 1e-5);
    CHECK_NEAR(ci.low, ci.mean - ci.half_width, 1e-12);
    CHECK_NEAR(ci.high, ci.mean + ci.half_width, 1e-12);

    const ConfidenceInterval empty = mean_confidence_interval({});
    CHECK_EQ(empty.n, std::size_t{0});
    CHECK_NEAR(empty.mean, 0.0, 1e-12);
    CHECK_NEAR(empty.half_width, 0.0, 1e-12);

    const ConfidenceInterval single = mean_confidence_interval({5.0});
    CHECK_EQ(single.n, std::size_t{1});
    CHECK_NEAR(single.low, 5.0, 1e-12);
    CHECK_NEAR(single.high, 5.0, 1e-12);

    const ProportionInterval balanced = wilson_interval(50, 100, 0.95);
    CHECK_NEAR(balanced.proportion, 0.5, 1e-12);
    CHECK_NEAR(balanced.low, 0.4038, 1e-3);
    CHECK_NEAR(balanced.high, 0.5962, 1e-3);

    const ProportionInterval perfect = wilson_interval(200, 200, 0.95);
    CHECK_NEAR(perfect.proportion, 1.0, 1e-12);
    CHECK(perfect.low > 0.97 && perfect.low < 0.99);
    CHECK_NEAR(perfect.high, 1.0, 1e-12);

    const ProportionInterval none = wilson_interval(0, 10, 0.95);
    CHECK_NEAR(none.proportion, 0.0, 1e-12);
    CHECK_NEAR(none.low, 0.0, 1e-12);
    CHECK(none.high > 0.2 && none.high < 0.4);

    const ProportionInterval empty_interval = wilson_interval(0, 0, 0.95);
    CHECK_NEAR(empty_interval.low, 0.0, 1e-12);
    CHECK_NEAR(empty_interval.high, 1.0, 1e-12);

    CHECK(throws_invalid_argument([] { (void)wilson_interval(11, 10); }));
    CHECK(throws_invalid_argument([] { (void)wilson_interval(1, 10, 1.0); }));
    CHECK(throws_invalid_argument([] { (void)mean_confidence_interval({1.0}, 0.0); }));
}

TEST_CASE(chi_square_goodness_of_fit) {
    const ChiSquareResult fair = chi_square_uniform({25, 25, 25, 25});
    CHECK_NEAR(fair.statistic, 0.0, 1e-12);
    CHECK_EQ(fair.degrees_of_freedom, std::size_t{3});
    CHECK_NEAR(fair.p_value, 1.0, 1e-12);
    CHECK(fair.uniform_at_5pct);

    const ChiSquareResult biased = chi_square_uniform({60, 40});
    CHECK_NEAR(biased.statistic, 4.0, 1e-12);
    CHECK_EQ(biased.degrees_of_freedom, std::size_t{1});
    CHECK_NEAR(biased.p_value, 0.0455002639, 1e-5);
    CHECK(!biased.uniform_at_5pct);

    const ChiSquareResult borderline = chi_square_uniform({59, 41});
    CHECK_NEAR(borderline.statistic, 3.24, 1e-12);
    CHECK(borderline.uniform_at_5pct);

    CHECK_NEAR(chi_square_p_value(3.841458820694124, 1), 0.05, 1e-6);
    CHECK_NEAR(chi_square_p_value(9.487729036781154, 4), 0.05, 1e-5);
    CHECK_NEAR(chi_square_p_value(16.918977604620448, 9), 0.05, 1e-5);

    CHECK(throws_invalid_argument([] { (void)chi_square_uniform({10}); }));
    CHECK(throws_invalid_argument([] { (void)chi_square_uniform({0, 0}); }));
    CHECK(throws_invalid_argument([] { (void)chi_square_p_value(1.0, 0); }));
    CHECK(throws_invalid_argument([] { (void)chi_square_p_value(-1.0, 1); }));
}

TEST_CASE(zipf_destination_distribution_matches_weights) {
    TrafficProfile profile;
    profile.rate_pps = 1000.0;
    profile.sources = {{0, 1.0}};
    profile.destinations = {{1, 1.0}, {2, 1.0}, {3, 1.0}};
    profile.destination_model = DestinationModel::Zipf;
    profile.zipf_exponent = 1.0;
    profile.min_size_bytes = 64;
    profile.max_size_bytes = 64;

    TrafficGenerator generator(profile, 12345);
    std::array<std::uint64_t, 3> counts{};
    const int samples = 30000;
    for (int i = 0; i < samples; ++i) {
        const PacketPlan plan = generator.next_packet();
        CHECK_EQ(plan.src, 0);
        CHECK(plan.dst >= 1 && plan.dst <= 3);
        ++counts[static_cast<std::size_t>(plan.dst - 1)];
    }

    const double total_weight = 1.0 + 0.5 + 1.0 / 3.0;
    const std::array<double, 3> expected = {1.0 / total_weight, 0.5 / total_weight,
                                            (1.0 / 3.0) / total_weight};
    for (std::size_t i = 0; i < counts.size(); ++i) {
        CHECK_NEAR(static_cast<double>(counts[i]) / samples, expected[i], 0.015);
    }
}

TEST_CASE(uniform_destinations_and_flow_sampling) {
    TrafficProfile uniform_profile;
    uniform_profile.rate_pps = 100.0;
    uniform_profile.sources = {{0, 1.0}};
    uniform_profile.destinations = {{1, 1.0}, {2, 1.0}, {3, 1.0}};
    uniform_profile.destination_model = DestinationModel::Uniform;
    TrafficGenerator uniform_generator(uniform_profile, 321);
    std::array<std::uint64_t, 3> counts{};
    const int samples = 30000;
    for (int i = 0; i < samples; ++i) {
        const PacketPlan plan = uniform_generator.next_packet();
        ++counts[static_cast<std::size_t>(plan.dst - 1)];
    }
    for (const std::uint64_t count : counts) {
        CHECK_NEAR(static_cast<double>(count) / samples, 1.0 / 3.0, 0.02);
    }

    TrafficProfile flow_profile;
    flow_profile.rate_pps = 100.0;
    flow_profile.flows = {{0, 1, 1.0}, {2, 3, 3.0}};
    flow_profile.min_size_bytes = 100;
    flow_profile.max_size_bytes = 100;
    TrafficGenerator flow_generator(flow_profile, 2024);
    int pair_01 = 0;
    int pair_23 = 0;
    int other = 0;
    const int flow_samples = 20000;
    for (int i = 0; i < flow_samples; ++i) {
        const PacketPlan plan = flow_generator.next_packet();
        CHECK_EQ(plan.size_bytes, 100);
        if (plan.src == 0 && plan.dst == 1) {
            ++pair_01;
        } else if (plan.src == 2 && plan.dst == 3) {
            ++pair_23;
        } else {
            ++other;
        }
    }
    CHECK_EQ(other, 0);
    CHECK(pair_01 > 0);
    CHECK_NEAR(static_cast<double>(pair_23) / flow_samples, 0.75, 0.02);
}

TEST_CASE(mmpp_long_run_rate_matches_stationary_average) {
    TrafficProfile profile;
    profile.rate_pps = 100.0;
    profile.sources = {{0, 1.0}};
    profile.destinations = {{1, 1.0}};
    profile.arrival_model = ArrivalModel::MarkovModulatedPoisson;
    // pi_high = 2 / (2 + 8) = 0.2 -> average rate = 0.8 * 100 + 0.2 * 1000 = 280 pps
    profile.mmpp = MmppConfig{100.0, 1000.0, 2.0, 8.0, false};

    TrafficGenerator generator(profile, 99);
    const int samples = 200000;
    double total_time = 0.0;
    for (int i = 0; i < samples; ++i) {
        total_time += generator.next_interval_seconds();
    }
    const double mean_interval = total_time / samples;
    const double average_rate = 1.0 / mean_interval;
    CHECK_NEAR(average_rate, 280.0, 20.0);

    // With q_low_to_high = 0 the chain never leaves the low state.
    TrafficProfile fixed_profile = profile;
    fixed_profile.mmpp = MmppConfig{100.0, 1000.0, 0.0, 8.0, false};
    TrafficGenerator fixed_generator(fixed_profile, 5);
    double fixed_total = 0.0;
    const int fixed_samples = 20000;
    for (int i = 0; i < fixed_samples; ++i) {
        fixed_total += fixed_generator.next_interval_seconds();
    }
    CHECK_NEAR(fixed_total / fixed_samples, 0.01, 0.001);

    TrafficGenerator first(profile, 77);
    TrafficGenerator second(profile, 77);
    for (int i = 0; i < 200; ++i) {
        CHECK(first.next_interval_seconds() == second.next_interval_seconds());
    }
}

TEST_CASE(traffic_generator_rejects_invalid_models) {
    TrafficProfile profile;
    profile.sources = {{0, 1.0}};
    profile.destinations = {{1, 1.0}};

    TrafficProfile bad_zipf = profile;
    bad_zipf.destination_model = DestinationModel::Zipf;
    bad_zipf.zipf_exponent = -1.0;
    CHECK(throws_invalid_argument([&] { TrafficGenerator generator(bad_zipf, 1); }));

    TrafficProfile bad_mmpp = profile;
    bad_mmpp.arrival_model = ArrivalModel::MarkovModulatedPoisson;
    bad_mmpp.mmpp = MmppConfig{0.0, 1000.0, 2.0, 8.0, false};
    CHECK(throws_invalid_argument([&] { TrafficGenerator generator(bad_mmpp, 1); }));

    TrafficProfile bad_q = profile;
    bad_q.arrival_model = ArrivalModel::MarkovModulatedPoisson;
    bad_q.mmpp = MmppConfig{100.0, 1000.0, -1.0, 8.0, false};
    CHECK(throws_invalid_argument([&] { TrafficGenerator generator(bad_q, 1); }));

    TrafficProfile bad_flows = profile;
    bad_flows.flows = {{0, 1, -1.0}};
    CHECK(throws_invalid_argument([&] { TrafficGenerator generator(bad_flows, 1); }));

    TrafficProfile zero_flows = profile;
    zero_flows.flows = {{0, 1, 0.0}, {1, 0, 0.0}};
    CHECK(throws_invalid_argument([&] { TrafficGenerator generator(zero_flows, 1); }));
}
