#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace prefix::net {

// Minimal RAII TCP socket wrapper over Winsock2 (Windows). Blocking sockets
// with select()-based timeouts for server event loops and tests.
class TcpSocket {
public:
    TcpSocket() noexcept = default;
    ~TcpSocket();

    TcpSocket(TcpSocket&& other) noexcept;
    TcpSocket& operator=(TcpSocket&& other) noexcept;
    TcpSocket(const TcpSocket&) = delete;
    TcpSocket& operator=(const TcpSocket&) = delete;

    [[nodiscard]] bool valid() const noexcept;
    void close() noexcept;

    // Creates a listening socket bound to INADDR_ANY:port (port 0 picks an
    // ephemeral port; read it back with local_port()).
    bool open_listener(std::uint16_t port, int backlog = 16, std::string* error = nullptr);
    [[nodiscard]] std::uint16_t local_port() const noexcept { return local_port_; }

    // Waits until the socket is readable. timeout_ms < 0 blocks forever.
    [[nodiscard]] bool wait_readable(int timeout_ms) const;
    std::optional<TcpSocket> accept();

    bool connect(const std::string& host, std::uint16_t port, std::string* error = nullptr);

    bool send_all(std::string_view data);
    bool send_all(const void* data, std::size_t size);

    // 1 = received bytes, 0 = timeout, -1 = peer closed or error.
    int recv_some(char* buffer, std::size_t capacity, int timeout_ms, std::size_t& received);

private:
    explicit TcpSocket(std::uintptr_t socket) noexcept : socket_(socket) {}

    static constexpr std::uintptr_t kInvalid = ~std::uintptr_t{0};
    std::uintptr_t socket_ = kInvalid;
    std::uint16_t local_port_ = 0;
};

} // namespace prefix::net
