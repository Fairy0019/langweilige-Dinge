#pragma once

#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace prefix {

// Fixed-capacity FIFO ring buffer. A capacity of 0 is allowed and behaves
// like a permanently full buffer (push always fails, pop always returns nullopt).
template <class T>
class RingBuffer {
public:
    explicit RingBuffer(std::size_t capacity = 0) : buffer_(capacity) {}

    [[nodiscard]] bool push(const T& value) {
        if (full()) {
            return false;
        }
        buffer_[tail_] = value;
        tail_ = (tail_ + 1) % buffer_.size();
        ++size_;
        return true;
    }

    [[nodiscard]] bool push(T&& value) {
        if (full()) {
            return false;
        }
        buffer_[tail_] = std::move(value);
        tail_ = (tail_ + 1) % buffer_.size();
        ++size_;
        return true;
    }

    [[nodiscard]] std::optional<T> pop() {
        if (empty()) {
            return std::nullopt;
        }
        T value = std::move(buffer_[head_]);
        head_ = (head_ + 1) % buffer_.size();
        --size_;
        return value;
    }

    // Precondition: !empty().
    [[nodiscard]] const T& front() const noexcept { return buffer_[head_]; }

    [[nodiscard]] bool empty() const noexcept { return size_ == 0; }
    [[nodiscard]] bool full() const noexcept { return size_ == buffer_.size(); }
    [[nodiscard]] std::size_t size() const noexcept { return size_; }
    [[nodiscard]] std::size_t capacity() const noexcept { return buffer_.size(); }

    void clear() noexcept {
        head_ = 0;
        tail_ = 0;
        size_ = 0;
    }

private:
    std::vector<T> buffer_;
    std::size_t head_ = 0;
    std::size_t tail_ = 0;
    std::size_t size_ = 0;
};

} // namespace prefix
