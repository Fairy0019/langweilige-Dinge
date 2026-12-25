#include "test_framework.hpp"

#include "prefix/lru_cache.hpp"

#include <string>

using namespace prefix;

TEST_CASE(lru_cache_evicts_least_recently_used) {
    LruCache<int, std::string> cache(2);
    cache.put(1, "one");
    cache.put(2, "two");
    CHECK_EQ(cache.size(), std::size_t{2});
    CHECK_EQ(cache.capacity(), std::size_t{2});

    const auto hit = cache.get(1); // 1 becomes most recent, 2 becomes LRU
    CHECK(hit.has_value());
    CHECK(*hit == "one");
    CHECK_EQ(cache.hits(), std::size_t{1});
    CHECK_EQ(cache.misses(), std::size_t{0});

    cache.put(3, "three"); // evicts 2
    CHECK(!cache.contains(2));
    CHECK(cache.contains(1));
    CHECK(cache.contains(3));
    CHECK_EQ(cache.evictions(), std::size_t{1});
    CHECK_EQ(cache.size(), std::size_t{2});
    CHECK_EQ(cache.keys().size(), std::size_t{2});
    CHECK_EQ(cache.keys()[0], 3);
    CHECK_EQ(cache.keys()[1], 1);

    const auto miss = cache.get(2);
    CHECK(!miss.has_value());
    CHECK_EQ(cache.misses(), std::size_t{1});
    CHECK_EQ(cache.hits(), std::size_t{1});
    CHECK_NEAR(cache.hit_rate(), 0.5, 1e-12);
}

TEST_CASE(lru_cache_updates_existing_entries_in_place) {
    LruCache<int, int> cache(2);
    cache.put(1, 10);
    cache.put(2, 20);
    cache.put(1, 11); // update existing, moves 1 to the front
    CHECK_EQ(cache.size(), std::size_t{2});
    CHECK_EQ(cache.evictions(), std::size_t{0});
    CHECK_EQ(cache.keys()[0], 1);
    CHECK_EQ(cache.keys()[1], 2);

    cache.put(3, 30); // evicts 2 (LRU)
    CHECK(!cache.contains(2));
    CHECK(cache.contains(1));
    CHECK(cache.contains(3));
    const auto one = cache.get(1);
    const auto three = cache.get(3);
    CHECK(one.has_value() && *one == 11);
    CHECK(three.has_value() && *three == 30);
}

TEST_CASE(lru_cache_handles_zero_capacity_erase_and_clear) {
    LruCache<int, int> zero(0);
    zero.put(1, 1);
    CHECK_EQ(zero.size(), std::size_t{0});
    CHECK(!zero.get(1).has_value());
    CHECK_EQ(zero.misses(), std::size_t{1});
    CHECK_NEAR(zero.hit_rate(), 0.0, 1e-12);

    LruCache<int, int> cache(3);
    cache.put(1, 1);
    cache.put(2, 2);
    CHECK(cache.erase(1));
    CHECK(!cache.erase(1));
    CHECK_EQ(cache.size(), std::size_t{1});
    CHECK(!cache.get(1).has_value());

    const auto hit = cache.get(2);
    CHECK(hit.has_value());
    CHECK_EQ(cache.hits(), std::size_t{1});
    CHECK_EQ(cache.misses(), std::size_t{1});
    CHECK_NEAR(cache.hit_rate(), 0.5, 1e-12);

    cache.put(3, 3);
    cache.put(4, 4);
    CHECK_EQ(cache.size(), std::size_t{3});
    CHECK_EQ(cache.evictions(), std::size_t{0});
    cache.clear();
    CHECK_EQ(cache.size(), std::size_t{0});
    CHECK_EQ(cache.hits(), std::size_t{0});
    CHECK_EQ(cache.misses(), std::size_t{0});
    CHECK_EQ(cache.evictions(), std::size_t{0});
    CHECK_NEAR(cache.hit_rate(), 0.0, 1e-12);
    CHECK(cache.keys().empty());
}
