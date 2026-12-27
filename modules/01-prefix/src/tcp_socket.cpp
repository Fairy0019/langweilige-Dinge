#include "prefix/tcp_socket.hpp"

#ifndef _WIN32
#error "tcp_socket.cpp currently targets Windows (Winsock2) only"
#endif

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>

namespace prefix::net {
namespace {

void ensure_winsock() {
    static const bool initialized = [] {
        WSADATA data{};
        return WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    if (!initialized) {
        throw std::runtime_error("WSAStartup failed");
    }
}

SOCKET to_socket(std::uintptr_t handle) noexcept {
    return static_cast<SOCKET>(handle);
}

std::string last_winsock_error(const char* prefix) {
    return std::string(prefix) + " (WSA error " + std::to_string(WSAGetLastError()) + ")";
}

} // namespace

TcpSocket::~TcpSocket() {
    close();
}

TcpSocket::TcpSocket(TcpSocket&& other) noexcept
    : socket_(other.socket_), local_port_(other.local_port_) {
    other.socket_ = kInvalid;
    other.local_port_ = 0;
}

TcpSocket& TcpSocket::operator=(TcpSocket&& other) noexcept {
    if (this != &other) {
        close();
        socket_ = other.socket_;
        local_port_ = other.local_port_;
        other.socket_ = kInvalid;
        other.local_port_ = 0;
    }
    return *this;
}

bool TcpSocket::valid() const noexcept {
    return socket_ != kInvalid;
}

void TcpSocket::close() noexcept {
    if (socket_ != kInvalid) {
        closesocket(to_socket(socket_));
        socket_ = kInvalid;
        local_port_ = 0;
    }
}

bool TcpSocket::open_listener(std::uint16_t port, int backlog, std::string* error) {
    try {
        ensure_winsock();
    } catch (const std::exception& e) {
        if (error != nullptr) {
            *error = e.what();
        }
        return false;
    }
    close();

    const SOCKET handle = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (handle == INVALID_SOCKET) {
        if (error != nullptr) {
            *error = last_winsock_error("socket() failed");
        }
        return false;
    }

    BOOL reuse = TRUE;
    setsockopt(handle, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(port);
    if (bind(handle, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == SOCKET_ERROR) {
        if (error != nullptr) {
            *error = last_winsock_error("bind() failed");
        }
        closesocket(handle);
        return false;
    }
    if (listen(handle, backlog) == SOCKET_ERROR) {
        if (error != nullptr) {
            *error = last_winsock_error("listen() failed");
        }
        closesocket(handle);
        return false;
    }

    sockaddr_in bound{};
    int bound_length = sizeof(bound);
    if (getsockname(handle, reinterpret_cast<sockaddr*>(&bound), &bound_length) == 0) {
        local_port_ = ntohs(bound.sin_port);
    }
    socket_ = static_cast<std::uintptr_t>(handle);
    return true;
}

bool TcpSocket::wait_readable(int timeout_ms) const {
    if (!valid()) {
        return false;
    }
    fd_set read_set;
    FD_ZERO(&read_set);
    FD_SET(to_socket(socket_), &read_set);
    timeval timeout{};
    if (timeout_ms >= 0) {
        timeout.tv_sec = timeout_ms / 1000;
        timeout.tv_usec = (timeout_ms % 1000) * 1000;
    }
    const int result = select(0, &read_set, nullptr, nullptr, timeout_ms >= 0 ? &timeout : nullptr);
    return result > 0 && FD_ISSET(to_socket(socket_), &read_set);
}

std::optional<TcpSocket> TcpSocket::accept() {
    if (!valid()) {
        return std::nullopt;
    }
    sockaddr_in peer{};
    int peer_length = sizeof(peer);
    const SOCKET client = ::accept(to_socket(socket_), reinterpret_cast<sockaddr*>(&peer), &peer_length);
    if (client == INVALID_SOCKET) {
        return std::nullopt;
    }
    return TcpSocket(static_cast<std::uintptr_t>(client));
}

bool TcpSocket::connect(const std::string& host, std::uint16_t port, std::string* error) {
    try {
        ensure_winsock();
    } catch (const std::exception& e) {
        if (error != nullptr) {
            *error = e.what();
        }
        return false;
    }
    close();

    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    addrinfo* results = nullptr;
    const std::string service = std::to_string(port);
    const std::string node = host.empty() ? std::string("127.0.0.1") : host;
    if (getaddrinfo(node.c_str(), service.c_str(), &hints, &results) != 0 || results == nullptr) {
        if (error != nullptr) {
            *error = last_winsock_error("getaddrinfo() failed");
        }
        return false;
    }

    bool connected = false;
    for (addrinfo* candidate = results; candidate != nullptr && !connected;
         candidate = candidate->ai_next) {
        const SOCKET handle = socket(candidate->ai_family, candidate->ai_socktype, candidate->ai_protocol);
        if (handle == INVALID_SOCKET) {
            continue;
        }
        if (::connect(handle, candidate->ai_addr, static_cast<int>(candidate->ai_addrlen)) == 0) {
            socket_ = static_cast<std::uintptr_t>(handle);
            connected = true;
        } else {
            closesocket(handle);
        }
    }
    freeaddrinfo(results);
    if (!connected && error != nullptr) {
        *error = last_winsock_error("connect() failed");
    }
    return connected;
}

bool TcpSocket::send_all(const void* data, std::size_t size) {
    if (!valid()) {
        return false;
    }
    const auto* bytes = static_cast<const char*>(data);
    std::size_t sent_total = 0;
    while (sent_total < size) {
        const int sent = send(to_socket(socket_), bytes + sent_total,
                              static_cast<int>(size - sent_total), 0);
        if (sent <= 0) {
            return false;
        }
        sent_total += static_cast<std::size_t>(sent);
    }
    return true;
}

bool TcpSocket::send_all(std::string_view data) {
    return send_all(data.data(), data.size());
}

int TcpSocket::recv_some(char* buffer, std::size_t capacity, int timeout_ms, std::size_t& received) {
    received = 0;
    if (!valid() || capacity == 0) {
        return -1;
    }
    if (timeout_ms >= 0 && !wait_readable(timeout_ms)) {
        return 0; // timeout (or the socket was closed under us)
    }
    const int result = recv(to_socket(socket_), buffer, static_cast<int>(capacity), 0);
    if (result > 0) {
        received = static_cast<std::size_t>(result);
        return 1;
    }
    return -1; // 0 = peer closed, SOCKET_ERROR = error
}

} // namespace prefix::net
