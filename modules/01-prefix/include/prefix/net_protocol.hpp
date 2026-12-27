#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prefix::net {

// Wire format:
//   [4-byte big-endian payload length][payload]
// payload:
//   TYPE\n
//   key1=value1\n
//   key2=value2\n
// Values escape '\\' -> "\\\\", '\n' -> "\\n", '\r' -> "\\r".
// This length-prefixed framing is what lets a TCP stream carry messages
// without relying on message boundaries ("粘包/拆包").
constexpr std::size_t kMaxFrameSize = 1u << 20; // 1 MiB

struct Message {
    std::string type;
    std::map<std::string, std::string> fields;

    [[nodiscard]] bool has(const std::string& key) const;
    [[nodiscard]] std::string get(const std::string& key, const std::string& fallback = {}) const;
};

std::string escape_value(std::string_view text);
std::optional<std::string> unescape_value(std::string_view text);

std::string encode_message(const Message& message);
std::optional<Message> decode_message(std::string_view payload);

std::vector<std::uint8_t> encode_frame(std::string_view payload);

class FrameDecoder {
public:
    // Appends bytes from the stream. Returns false if the framing is invalid
    // (zero-length or oversized frame); the decoder then stays failed.
    bool feed(const std::uint8_t* data, std::size_t size);
    bool feed(std::string_view bytes);

    [[nodiscard]] bool has_frame() const noexcept;
    [[nodiscard]] std::string pop_frame(); // precondition: has_frame()
    [[nodiscard]] std::size_t buffered_bytes() const noexcept { return buffer_.size(); }
    [[nodiscard]] bool failed() const noexcept { return failed_; }
    void clear();

private:
    bool validate_front();

    std::vector<std::uint8_t> buffer_;
    bool failed_ = false;
};

} // namespace prefix::net
