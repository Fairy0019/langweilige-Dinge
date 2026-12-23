#pragma once

#include <cstddef>
#include <functional>
#include <utility>
#include <vector>

namespace prefix {

// Binary heap with the same comparator convention as std::priority_queue:
// Compare(a, b) == true means a has lower priority than b.
// Default Compare = std::greater<T> gives a min-heap.
template <class T, class Compare = std::greater<T>>
class BinaryHeap {
public:
    BinaryHeap() = default;
    explicit BinaryHeap(Compare comp) : comp_(std::move(comp)) {}

    void reserve(std::size_t capacity) { data_.reserve(capacity); }

    [[nodiscard]] bool empty() const noexcept { return data_.empty(); }
    [[nodiscard]] std::size_t size() const noexcept { return data_.size(); }

    // Precondition: !empty().
    [[nodiscard]] const T& top() const noexcept { return data_.front(); }

    void push(const T& value) {
        data_.push_back(value);
        sift_up(data_.size() - 1);
    }

    void push(T&& value) {
        data_.push_back(std::move(value));
        sift_up(data_.size() - 1);
    }

    // Precondition: !empty().
    T pop() {
        T result = std::move(data_.front());
        if (data_.size() == 1) {
            data_.pop_back();
        } else {
            data_.front() = std::move(data_.back());
            data_.pop_back();
            sift_down(0);
        }
        return result;
    }

    void clear() noexcept { data_.clear(); }

private:
    void sift_up(std::size_t index) {
        while (index > 0) {
            const std::size_t parent = (index - 1) / 2;
            if (!comp_(data_[parent], data_[index])) {
                break;
            }
            std::swap(data_[parent], data_[index]);
            index = parent;
        }
    }

    void sift_down(std::size_t index) {
        const std::size_t count = data_.size();
        for (;;) {
            const std::size_t left = index * 2 + 1;
            const std::size_t right = left + 1;
            std::size_t best = index;
            if (left < count && comp_(data_[best], data_[left])) {
                best = left;
            }
            if (right < count && comp_(data_[best], data_[right])) {
                best = right;
            }
            if (best == index) {
                break;
            }
            std::swap(data_[index], data_[best]);
            index = best;
        }
    }

    std::vector<T> data_;
    Compare comp_{};
};

} // namespace prefix
