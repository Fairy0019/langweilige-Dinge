#pragma once

#include <cstddef>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace prefix {

// LRU cache: hash map (unordered_map) for O(1) lookup plus a hand-written
// doubly linked list for recency ordering. get() is a hit or miss and moves
// the entry to the front. put() inserts/updates and evicts the least recently
// used entry when the cache exceeds its capacity. Capacity 0 caches nothing.
template <class Key, class Value>
class LruCache {
public:
    explicit LruCache(std::size_t capacity) : capacity_(capacity) {}

    LruCache(const LruCache&) = delete;
    LruCache& operator=(const LruCache&) = delete;

    ~LruCache() { clear(); }

    [[nodiscard]] std::optional<Value> get(const Key& key) {
        const auto found = index_.find(key);
        if (found == index_.end()) {
            ++misses_;
            return std::nullopt;
        }
        ++hits_;
        Node* node = found->second;
        move_to_front(node);
        return node->value;
    }

    void put(const Key& key, const Value& value) {
        if (capacity_ == 0) {
            return;
        }
        const auto found = index_.find(key);
        if (found != index_.end()) {
            Node* node = found->second;
            node->value = value;
            move_to_front(node);
            return;
        }
        Node* node = new Node{key, value, nullptr, nullptr};
        index_.emplace(key, node);
        add_front(node);
        ++size_;
        if (size_ > capacity_) {
            evict_least_recently_used();
        }
    }

    bool erase(const Key& key) {
        const auto found = index_.find(key);
        if (found == index_.end()) {
            return false;
        }
        Node* node = found->second;
        index_.erase(found);
        unlink(node);
        delete node;
        --size_;
        return true;
    }

    [[nodiscard]] bool contains(const Key& key) const {
        return index_.find(key) != index_.end();
    }

    void clear() {
        Node* node = head_;
        while (node != nullptr) {
            Node* next = node->next;
            delete node;
            node = next;
        }
        head_ = nullptr;
        tail_ = nullptr;
        size_ = 0;
        index_.clear();
        hits_ = 0;
        misses_ = 0;
        evictions_ = 0;
    }

    [[nodiscard]] std::size_t capacity() const noexcept { return capacity_; }
    [[nodiscard]] std::size_t size() const noexcept { return size_; }
    [[nodiscard]] std::size_t hits() const noexcept { return hits_; }
    [[nodiscard]] std::size_t misses() const noexcept { return misses_; }
    [[nodiscard]] std::size_t evictions() const noexcept { return evictions_; }

    [[nodiscard]] double hit_rate() const noexcept {
        const std::size_t total = hits_ + misses_;
        return total == 0 ? 0.0 : static_cast<double>(hits_) / static_cast<double>(total);
    }

    // Exposes the current recency order from most to least recent (for tests
    // and visualization).
    [[nodiscard]] std::vector<Key> keys() const {
        std::vector<Key> result;
        result.reserve(size_);
        for (const Node* node = head_; node != nullptr; node = node->next) {
            result.push_back(node->key);
        }
        return result;
    }

private:
    struct Node {
        Key key;
        Value value;
        Node* prev = nullptr;
        Node* next = nullptr;
    };

    void add_front(Node* node) {
        node->prev = nullptr;
        node->next = head_;
        if (head_ != nullptr) {
            head_->prev = node;
        }
        head_ = node;
        if (tail_ == nullptr) {
            tail_ = node;
        }
    }

    void unlink(Node* node) {
        if (node->prev != nullptr) {
            node->prev->next = node->next;
        } else {
            head_ = node->next;
        }
        if (node->next != nullptr) {
            node->next->prev = node->prev;
        } else {
            tail_ = node->prev;
        }
        node->prev = nullptr;
        node->next = nullptr;
    }

    void move_to_front(Node* node) {
        if (node == head_) {
            return;
        }
        unlink(node);
        add_front(node);
    }

    void evict_least_recently_used() {
        if (tail_ == nullptr) {
            return;
        }
        Node* victim = tail_;
        index_.erase(victim->key);
        unlink(victim);
        delete victim;
        --size_;
        ++evictions_;
    }

    std::size_t capacity_ = 0;
    std::size_t size_ = 0;
    Node* head_ = nullptr;
    Node* tail_ = nullptr;
    std::unordered_map<Key, Node*> index_;
    std::size_t hits_ = 0;
    std::size_t misses_ = 0;
    std::size_t evictions_ = 0;
};

} // namespace prefix
