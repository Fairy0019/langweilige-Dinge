#include "test_framework.hpp"

#include "prefix/binary_heap.hpp"
#include "prefix/ring_buffer.hpp"

#include <algorithm>
#include <functional>
#include <queue>
#include <random>
#include <vector>

using namespace prefix;

namespace {

template <class T>
T take(RingBuffer<T>& buffer) {
    std::optional<T> value = buffer.pop();
    CHECK(value.has_value());
    return *value;
}

} // namespace

TEST_CASE(binary_heap_pops_in_priority_order) {
    BinaryHeap<int, std::greater<int>> heap;
    std::mt19937 rng(7);
    std::uniform_int_distribution<int> dist(-1000, 1000);

    std::vector<int> values;
    values.reserve(500);
    for (int i = 0; i < 500; ++i) {
        const int value = dist(rng);
        values.push_back(value);
        heap.push(value);
    }
    std::sort(values.begin(), values.end());

    CHECK_EQ(heap.size(), std::size_t{500});
    for (const int expected : values) {
        CHECK_EQ(heap.top(), expected);
        CHECK_EQ(heap.pop(), expected);
    }
    CHECK(heap.empty());
}

TEST_CASE(binary_heap_matches_std_priority_queue) {
    BinaryHeap<int, std::greater<int>> heap;
    std::priority_queue<int, std::vector<int>, std::greater<int>> oracle;
    std::mt19937 rng(99);
    std::uniform_int_distribution<int> value_dist(0, 10000);
    std::uniform_int_distribution<int> op_dist(0, 2);

    for (int i = 0; i < 2000; ++i) {
        if (oracle.empty() || op_dist(rng) != 0) {
            const int value = value_dist(rng);
            heap.push(value);
            oracle.push(value);
        } else {
            CHECK_EQ(heap.top(), oracle.top());
            CHECK_EQ(heap.pop(), oracle.top());
            oracle.pop();
        }
        CHECK_EQ(heap.size(), oracle.size());
    }

    while (!oracle.empty()) {
        CHECK_EQ(heap.top(), oracle.top());
        CHECK_EQ(heap.pop(), oracle.top());
        oracle.pop();
    }
    CHECK(heap.empty());
}

TEST_CASE(ring_buffer_wraps_around) {
    RingBuffer<int> buffer(3);
    CHECK(buffer.empty());
    CHECK(!buffer.full());
    CHECK_EQ(buffer.capacity(), std::size_t{3});

    CHECK(buffer.push(1));
    CHECK(buffer.push(2));
    CHECK(buffer.push(3));
    CHECK(buffer.full());
    CHECK(!buffer.push(4));
    CHECK_EQ(buffer.front(), 1);

    CHECK_EQ(take(buffer), 1);
    CHECK_EQ(take(buffer), 2);
    CHECK(buffer.push(4));
    CHECK(buffer.push(5));
    CHECK(buffer.full());
    CHECK(!buffer.push(6));

    CHECK_EQ(take(buffer), 3);
    CHECK_EQ(take(buffer), 4);
    CHECK_EQ(take(buffer), 5);
    CHECK(buffer.empty());
    CHECK(!buffer.pop().has_value());

    RingBuffer<int> zero(0);
    CHECK(zero.empty());
    CHECK(zero.full());
    CHECK(!zero.push(1));
    CHECK(!zero.pop().has_value());
}
