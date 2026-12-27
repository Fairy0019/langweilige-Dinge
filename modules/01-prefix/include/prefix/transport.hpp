#pragma once

#include "prefix/tcp_socket.hpp"

#include <cstddef>
#include <string_view>
#include <utility>

namespace prefix::net {

// Byte-stream transport used by ArenaServer / prefix_client. Plain TCP and
// TLS share this interface so upper layers do not care which one is used.
class Transport {
public:
    virtual ~Transport() = default;

    [[nodiscard]] virtual bool valid() const noexcept = 0;
    virtual void close() noexcept = 0;
    virtual bool send_all(const void* data, std::size_t size) = 0;
    bool send_all(std::string_view data) { return send_all(data.data(), data.size()); }

    // 1 = received bytes, 0 = timeout, -1 = peer closed or error.
    virtual int recv_some(char* buffer, std::size_t capacity, int timeout_ms, std::size_t& received) = 0;
};

class TcpTransport final : public Transport {
public:
    explicit TcpTransport(TcpSocket socket) : socket_(std::move(socket)) {}

    [[nodiscard]] TcpSocket& socket() noexcept { return socket_; }
    [[nodiscard]] bool valid() const noexcept override { return socket_.valid(); }
    void close() noexcept override { socket_.close(); }
    bool send_all(const void* data, std::size_t size) override { return socket_.send_all(data, size); }
    int recv_some(char* buffer, std::size_t capacity, int timeout_ms, std::size_t& received) override {
        return socket_.recv_some(buffer, capacity, timeout_ms, received);
    }

private:
    TcpSocket socket_;
};

} // namespace prefix::net
