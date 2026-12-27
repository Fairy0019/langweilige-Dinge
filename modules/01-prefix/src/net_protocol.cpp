#include "prefix/net_protocol.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace prefix::net {
namespace {

std::uint32_t read_length(const std::vector<std::uint8_t>& buffer) {
    return (static_cast<std::uint32_t>(buffer[0]) << 24) |
           (static_cast<std::uint32_t>(buffer[1]) << 16) |
           (static_cast<std::uint32_t>(buffer[2]) << 8) |
           static_cast<std::uint32_t>(buffer[3]);
}

bool valid_type(std::string_view type) {
    if (type.empty()) {
        return false;
    }
    for (const char ch : type) {
        if (ch == '\n' || ch == '\r' || ch == '=') {
            return false;
        }
    }
    return true;
}

} // namespace

bool Message::has(const std::string& key) const {
    return fields.find(key) != fields.end();
}

std::string Message::get(const std::string& key, const std::string& fallback) const {
    const auto found = fields.find(key);
    return found == fields.end() ? fallback : found->second;
}

std::string escape_value(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char ch : text) {
        if (ch == '\\') {
            out += "\\\\";
        } else if (ch == '\n') {
            out += "\\n";
        } else if (ch == '\r') {
            out += "\\r";
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

std::optional<std::string> unescape_value(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char ch = text[i];
        if (ch != '\\') {
            out.push_back(ch);
            continue;
        }
        if (i + 1 >= text.size()) {
            return std::nullopt; // dangling escape
        }
        const char next = text[++i];
        if (next == '\\') {
            out.push_back('\\');
        } else if (next == 'n') {
            out.push_back('\n');
        } else if (next == 'r') {
            out.push_back('\r');
        } else {
            return std::nullopt;
        }
    }
    return out;
}

std::string encode_message(const Message& message) {
    if (!valid_type(message.type)) {
        throw std::invalid_argument("invalid message type");
    }
    std::string payload = message.type;
    payload.push_back('\n');
    for (const auto& entry : message.fields) {
        if (entry.first.empty() || entry.first.find('=') != std::string::npos ||
            entry.first.find('\n') != std::string::npos || entry.first.find('\r') != std::string::npos) {
            throw std::invalid_argument("invalid message field key");
        }
        payload += entry.first;
        payload.push_back('=');
        payload += escape_value(entry.second);
        payload.push_back('\n');
    }
    return payload;
}

std::optional<Message> decode_message(std::string_view payload) {
    if (payload.empty()) {
        return std::nullopt;
    }
    const std::size_t first_newline = payload.find('\n');
    const std::string_view type =
        first_newline == std::string_view::npos ? payload : payload.substr(0, first_newline);
    if (!valid_type(type)) {
        return std::nullopt;
    }
    Message message;
    message.type = std::string(type);
    if (first_newline == std::string_view::npos) {
        return message;
    }

    std::size_t position = first_newline + 1;
    while (position < payload.size()) {
        const std::size_t newline = payload.find('\n', position);
        const std::string_view line =
            newline == std::string_view::npos ? payload.substr(position)
                                              : payload.substr(position, newline - position);
        if (!line.empty()) {
            const std::size_t equals = line.find('=');
            if (equals == std::string_view::npos || equals == 0) {
                return std::nullopt;
            }
            const std::string key(line.substr(0, equals));
            const std::optional<std::string> value = unescape_value(line.substr(equals + 1));
            if (!value.has_value()) {
                return std::nullopt;
            }
            message.fields[key] = *value;
        }
        if (newline == std::string_view::npos) {
            break;
        }
        position = newline + 1;
    }
    return message;
}

std::vector<std::uint8_t> encode_frame(std::string_view payload) {
    if (payload.empty() || payload.size() > kMaxFrameSize) {
        throw std::invalid_argument("invalid frame payload size");
    }
    const auto length = static_cast<std::uint32_t>(payload.size());
    std::vector<std::uint8_t> frame;
    frame.reserve(4 + payload.size());
    frame.push_back(static_cast<std::uint8_t>((length >> 24) & 0xFFu));
    frame.push_back(static_cast<std::uint8_t>((length >> 16) & 0xFFu));
    frame.push_back(static_cast<std::uint8_t>((length >> 8) & 0xFFu));
    frame.push_back(static_cast<std::uint8_t>(length & 0xFFu));
    frame.insert(frame.end(), payload.begin(), payload.end());
    return frame;
}

bool FrameDecoder::validate_front() {
    if (failed_) {
        return false;
    }
    if (buffer_.size() < 4) {
        return true;
    }
    const std::uint32_t length = read_length(buffer_);
    if (length == 0 || length > kMaxFrameSize) {
        failed_ = true;
        buffer_.clear();
        return false;
    }
    return true;
}

bool FrameDecoder::feed(const std::uint8_t* data, std::size_t size) {
    if (failed_) {
        return false;
    }
    if (size > 0) {
        buffer_.insert(buffer_.end(), data, data + size);
    }
    return validate_front();
}

bool FrameDecoder::feed(std::string_view bytes) {
    return feed(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
}

bool FrameDecoder::has_frame() const noexcept {
    if (failed_ || buffer_.size() < 4) {
        return false;
    }
    const std::uint32_t length = read_length(buffer_);
    return length > 0 && length <= kMaxFrameSize && buffer_.size() >= 4 + static_cast<std::size_t>(length);
}

std::string FrameDecoder::pop_frame() {
    if (!has_frame()) {
        throw std::logic_error("FrameDecoder::pop_frame called without a complete frame");
    }
    const std::uint32_t length = read_length(buffer_);
    const auto begin = buffer_.begin() + 4;
    std::string payload(reinterpret_cast<const char*>(&*begin), static_cast<std::size_t>(length));
    buffer_.erase(buffer_.begin(), buffer_.begin() + 4 + static_cast<std::ptrdiff_t>(length));
    validate_front();
    return payload;
}

void FrameDecoder::clear() {
    buffer_.clear();
    failed_ = false;
}

} // namespace prefix::net
