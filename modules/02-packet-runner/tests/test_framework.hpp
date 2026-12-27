#pragma once

#include <cmath>
#include <functional>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace testing {

struct TestCase {
    std::string name;
    std::function<void()> fn;
};

inline std::vector<TestCase>& registry() {
    static std::vector<TestCase> cases;
    return cases;
}

struct Registrar {
    Registrar(std::string name, std::function<void()> fn) {
        registry().push_back(TestCase{std::move(name), std::move(fn)});
    }
};

class Failure : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

inline int run_all(const std::string& filter = {}) {
    int failed = 0;
    std::size_t executed = 0;
    for (const TestCase& test : registry()) {
        if (!filter.empty() && test.name.find(filter) == std::string::npos) {
            continue;
        }
        ++executed;
        try {
            test.fn();
            std::cout << "[PASS] " << test.name << std::endl;
        } catch (const std::exception& e) {
            ++failed;
            std::cout << "[FAIL] " << test.name << ": " << e.what() << std::endl;
        }
    }
    std::cout << "\n" << (executed - static_cast<std::size_t>(failed)) << "/" << executed
              << " tests passed\n";
    return failed == 0 ? 0 : 1;
}

} // namespace testing

#define TEST_CASE(name)                                                       \
    static void name();                                                       \
    static const ::testing::Registrar reg_##name(#name, name);                \
    static void name()

#define CHECK(condition)                                                      \
    do {                                                                      \
        if (!(condition)) {                                                   \
            std::ostringstream oss_;                                          \
            oss_ << __FILE__ << ":" << __LINE__                               \
                 << ": CHECK failed: " #condition;                            \
            throw ::testing::Failure(oss_.str());                             \
        }                                                                     \
    } while (false)

#define CHECK_EQ(actual, expected)                                            \
    do {                                                                      \
        const auto& actual_ = (actual);                                       \
        const auto& expected_ = (expected);                                   \
        if (!(actual_ == expected_)) {                                        \
            std::ostringstream oss_;                                          \
            oss_ << __FILE__ << ":" << __LINE__                               \
                 << ": CHECK_EQ failed: " #actual " == " #expected            \
                 << " (got " << actual_ << ", expected " << expected_ << ")"; \
            throw ::testing::Failure(oss_.str());                             \
        }                                                                     \
    } while (false)

#define CHECK_NEAR(actual, expected, epsilon)                                 \
    do {                                                                      \
        const double actual_ = static_cast<double>(actual);                   \
        const double expected_ = static_cast<double>(expected);               \
        if (std::fabs(actual_ - expected_) > (epsilon)) {                     \
            std::ostringstream oss_;                                          \
            oss_ << __FILE__ << ":" << __LINE__                               \
                 << ": CHECK_NEAR failed: " #actual " ~= " #expected          \
                 << " (got " << actual_ << ", expected " << expected_         \
                 << ", epsilon " << (epsilon) << ")";                         \
            throw ::testing::Failure(oss_.str());                             \
        }                                                                     \
    } while (false)
