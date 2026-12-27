#pragma once

#include "prefix/tcp_socket.hpp"
#include "prefix/transport.hpp"

#include <cstddef>
#include <memory>
#include <string>

namespace prefix::net {

#ifdef PREFIX_HAS_TLS
// TLS 1.2 over Windows SChannel. A server context owns the PFX certificate
// and credentials; a client context owns the pinned server certificate and
// outbound credentials. Contexts are shared by connections; each connection
// gets its own TlsTransport.
class TlsServerContext {
public:
    TlsServerContext(const std::string& pfx_file, const std::string& password, std::string* error = nullptr);
    ~TlsServerContext();
    TlsServerContext(const TlsServerContext&) = delete;
    TlsServerContext& operator=(const TlsServerContext&) = delete;

    struct Impl;
    [[nodiscard]] Impl* impl() const noexcept { return impl_.get(); }

private:
    std::unique_ptr<Impl> impl_;
};

class TlsClientContext {
public:
    // cert_pem_file pins the server certificate (compare DER bytes). When
    // insecure is true no pinning is done (test/demo only).
    TlsClientContext(const std::string& cert_pem_file, bool insecure, std::string* error = nullptr);
    ~TlsClientContext();
    TlsClientContext(const TlsClientContext&) = delete;
    TlsClientContext& operator=(const TlsClientContext&) = delete;

    struct Impl;
    [[nodiscard]] Impl* impl() const noexcept { return impl_.get(); }

private:
    std::unique_ptr<Impl> impl_;
};

class TlsTransport final : public Transport {
public:
    TlsTransport(TcpSocket socket, std::shared_ptr<TlsServerContext> context);
    TlsTransport(TcpSocket socket, std::shared_ptr<TlsClientContext> context, std::string server_name);
    ~TlsTransport() override;
    TlsTransport(const TlsTransport&) = delete;
    TlsTransport& operator=(const TlsTransport&) = delete;

    // Runs the handshake. Must be called once before send/recv.
    bool handshake(int timeout_ms, std::string* error = nullptr);

    [[nodiscard]] bool established() const noexcept;
    [[nodiscard]] bool valid() const noexcept override;
    void close() noexcept override;
    bool send_all(const void* data, std::size_t size) override;
    int recv_some(char* buffer, std::size_t capacity, int timeout_ms, std::size_t& received) override;

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};
#else
// Stubs when TLS is disabled at configure time (PREFIX_ENABLE_TLS=OFF).
class TlsServerContext {
public:
    TlsServerContext(const std::string&, const std::string&, std::string* error = nullptr) {
        if (error != nullptr) {
            *error = "TLS support not built (configure with PREFIX_ENABLE_TLS=ON on Windows)";
        }
    }
};

class TlsClientContext {
public:
    TlsClientContext(const std::string&, bool, std::string* error = nullptr) {
        if (error != nullptr) {
            *error = "TLS support not built (configure with PREFIX_ENABLE_TLS=ON on Windows)";
        }
    }
};

class TlsTransport final : public Transport {
public:
    TlsTransport(TcpSocket, std::shared_ptr<TlsServerContext>) {}
    TlsTransport(TcpSocket, std::shared_ptr<TlsClientContext>, std::string) {}
    bool handshake(int, std::string* error = nullptr) {
        if (error != nullptr) {
            *error = "TLS support not built (configure with PREFIX_ENABLE_TLS=ON on Windows)";
        }
        return false;
    }
    [[nodiscard]] bool established() const noexcept { return false; }
    [[nodiscard]] bool valid() const noexcept override { return false; }
    void close() noexcept override {}
    bool send_all(const void*, std::size_t) override { return false; }
    int recv_some(char*, std::size_t, int, std::size_t& received) override {
        received = 0;
        return -1;
    }
};
#endif

} // namespace prefix::net
