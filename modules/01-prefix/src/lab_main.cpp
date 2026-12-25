#include "prefix/stats.hpp"
#include "prefix/traffic.hpp"

#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <random>
#include <string>
#include <vector>

namespace {

void print_usage(const char* program) {
    std::cout << "Usage: " << program << " <command> [args]\n"
              << "\n"
              << "Commands:\n"
              << "  mmpp <low_pps> <high_pps> <q_low_to_high> <q_high_to_low> <samples> <seed>\n"
              << "      compare the analytic MMPP average rate with simulation\n"
              << "  chi-square <bins> <samples> <seed>\n"
              << "      chi-square uniformity test on mt19937_64 draws\n"
              << "  zipf <exponent> <ranks> <samples> <seed>\n"
              << "      compare theoretical Zipf weights with sampled frequencies\n"
              << "  help\n";
}

bool parse_u64(const std::string& text, std::uint64_t& out) {
    try {
        std::size_t pos = 0;
        const unsigned long long value = std::stoull(text, &pos, 10);
        if (pos != text.size()) {
            return false;
        }
        out = static_cast<std::uint64_t>(value);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool parse_double(const std::string& text, double& out) {
    try {
        std::size_t pos = 0;
        const double value = std::stod(text, &pos);
        if (pos != text.size() || !std::isfinite(value)) {
            return false;
        }
        out = value;
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

int run_mmpp(int argc, char** argv) {
    if (argc != 8) {
        std::cerr << "error: usage: mmpp <low_pps> <high_pps> <q_low_to_high> <q_high_to_low> <samples> <seed>\n";
        return 2;
    }
    double low = 0.0;
    double high = 0.0;
    double q_low_to_high = 0.0;
    double q_high_to_low = 0.0;
    std::uint64_t samples = 0;
    std::uint64_t seed = 0;
    if (!parse_double(argv[2], low) || !(low > 0.0) || !parse_double(argv[3], high) || !(high > 0.0) ||
        !parse_double(argv[4], q_low_to_high) || q_low_to_high < 0.0 ||
        !parse_double(argv[5], q_high_to_low) || q_high_to_low < 0.0 ||
        !parse_u64(argv[6], samples) || samples == 0 || !parse_u64(argv[7], seed)) {
        std::cerr << "error: invalid mmpp arguments\n";
        return 2;
    }
    if (!(q_low_to_high + q_high_to_low > 0.0)) {
        std::cerr << "error: q_low_to_high + q_high_to_low must be positive\n";
        return 2;
    }

    prefix::TrafficProfile profile;
    profile.rate_pps = 1.0;
    profile.sources = {{0, 1.0}};
    profile.destinations = {{1, 1.0}};
    profile.arrival_model = prefix::ArrivalModel::MarkovModulatedPoisson;
    profile.mmpp = prefix::MmppConfig{low, high, q_low_to_high, q_high_to_low, false};

    prefix::TrafficGenerator generator(profile, seed);
    double total_seconds = 0.0;
    for (std::uint64_t i = 0; i < samples; ++i) {
        total_seconds += generator.next_interval_seconds();
    }
    const double simulated_rate = static_cast<double>(samples) / total_seconds;
    const double pi_high = q_low_to_high / (q_low_to_high + q_high_to_low);
    const double analytic_rate = (1.0 - pi_high) * low + pi_high * high;
    const double relative_error = std::fabs(simulated_rate - analytic_rate) / analytic_rate * 100.0;

    std::cout << std::fixed << std::setprecision(2);
    std::cout << "MMPP: low=" << low << " pps, high=" << high << " pps, q_low_to_high="
              << q_low_to_high << "/s, q_high_to_low=" << q_high_to_low << "/s\n";
    std::cout << std::setprecision(4) << "pi_high (analytic)  : " << pi_high << "\n";
    std::cout << std::setprecision(2) << "avg rate (analytic) : " << analytic_rate << " pps\n";
    std::cout << "avg rate (simulated): " << simulated_rate << " pps\n";
    std::cout << "relative error      : " << relative_error << "%\n";
    return 0;
}

int run_chi_square(int argc, char** argv) {
    if (argc != 5) {
        std::cerr << "error: usage: chi-square <bins> <samples> <seed>\n";
        return 2;
    }
    std::uint64_t bins = 0;
    std::uint64_t samples = 0;
    std::uint64_t seed = 0;
    if (!parse_u64(argv[2], bins) || bins < 2 || bins > 1000000 || !parse_u64(argv[3], samples) ||
        samples == 0 || !parse_u64(argv[4], seed)) {
        std::cerr << "error: invalid chi-square arguments\n";
        return 2;
    }

    std::mt19937_64 rng(seed);
    std::uniform_int_distribution<std::uint64_t> distribution(0, bins - 1);
    std::vector<std::uint64_t> counts(static_cast<std::size_t>(bins), 0);
    for (std::uint64_t i = 0; i < samples; ++i) {
        ++counts[static_cast<std::size_t>(distribution(rng))];
    }
    const prefix::ChiSquareResult result = prefix::chi_square_uniform(counts);

    std::cout << std::fixed << std::setprecision(4);
    std::cout << "Chi-square uniformity test: bins=" << bins << ", samples=" << samples
              << ", seed=" << seed << "\n";
    std::cout << "statistic = " << result.statistic << ", df = " << result.degrees_of_freedom
              << ", p-value = " << result.p_value << "\n";
    std::cout << "verdict   = "
              << (result.uniform_at_5pct ? "consistent with uniform (fail to reject at alpha=0.05)"
                                         : "not uniform at alpha=0.05")
              << "\n";
    return 0;
}

int run_zipf(int argc, char** argv) {
    if (argc != 6) {
        std::cerr << "error: usage: zipf <exponent> <ranks> <samples> <seed>\n";
        return 2;
    }
    double exponent = 0.0;
    std::uint64_t ranks = 0;
    std::uint64_t samples = 0;
    std::uint64_t seed = 0;
    if (!parse_double(argv[2], exponent) || exponent < 0.0 || !parse_u64(argv[3], ranks) ||
        ranks == 0 || ranks > 10000 || !parse_u64(argv[4], samples) || samples == 0 ||
        !parse_u64(argv[5], seed)) {
        std::cerr << "error: invalid zipf arguments\n";
        return 2;
    }

    prefix::TrafficProfile profile;
    profile.rate_pps = 1.0;
    profile.sources = {{0, 1.0}};
    for (std::uint64_t rank = 0; rank < ranks; ++rank) {
        profile.destinations.push_back(prefix::WeightedNode{static_cast<int>(rank + 1), 1.0});
    }
    profile.destination_model = prefix::DestinationModel::Zipf;
    profile.zipf_exponent = exponent;
    profile.min_size_bytes = 64;
    profile.max_size_bytes = 64;

    prefix::TrafficGenerator generator(profile, seed);
    std::vector<std::uint64_t> counts(static_cast<std::size_t>(ranks), 0);
    for (std::uint64_t i = 0; i < samples; ++i) {
        const prefix::PacketPlan plan = generator.next_packet();
        const std::size_t index = static_cast<std::size_t>(plan.dst - 1);
        if (index < counts.size()) {
            ++counts[index];
        }
    }

    double weight_sum = 0.0;
    for (std::uint64_t rank = 0; rank < ranks; ++rank) {
        weight_sum += 1.0 / std::pow(static_cast<double>(rank + 1), exponent);
    }

    std::cout << std::fixed << std::setprecision(4);
    std::cout << "Zipf destinations: exponent=" << exponent << ", ranks=" << ranks
              << ", samples=" << samples << ", seed=" << seed << "\n";
    std::cout << "rank  theoretical  empirical  count\n";
    for (std::uint64_t rank = 0; rank < ranks; ++rank) {
        const double theoretical =
            (1.0 / std::pow(static_cast<double>(rank + 1), exponent)) / weight_sum;
        const double empirical = static_cast<double>(counts[static_cast<std::size_t>(rank)]) /
                                 static_cast<double>(samples);
        std::cout << std::setw(4) << (rank + 1) << "  " << std::setw(11) << theoretical << "  "
                  << std::setw(9) << empirical << "  " << counts[static_cast<std::size_t>(rank)]
                  << "\n";
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        print_usage(argv[0]);
        return 1;
    }
    const std::string command = argv[1];
    if (command == "help" || command == "--help" || command == "-h") {
        print_usage(argv[0]);
        return 0;
    }
    try {
        if (command == "mmpp") {
            return run_mmpp(argc, argv);
        }
        if (command == "chi-square") {
            return run_chi_square(argc, argv);
        }
        if (command == "zipf") {
            return run_zipf(argc, argv);
        }
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
    std::cerr << "error: unknown command " << command << "\n";
    print_usage(argv[0]);
    return 2;
}
