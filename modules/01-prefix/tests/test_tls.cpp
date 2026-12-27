#include "test_framework.hpp"

#include "prefix/tcp_socket.hpp"
#include "prefix/tls_socket.hpp"
#include "prefix/transport.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <thread>

using namespace prefix::net;

namespace {

std::string cert_path(const char* name) {
    return std::string(PREFIX_TEST_CERT_DIR) + "/" + name;
}

} // namespace

#ifdef PREFIX_HAS_TLS

TEST_CASE(tls_loopback_echo_and_certificate_pinning) {
    std::string error;
    auto server_context =
        std::make_shared<TlsServerContext>(cert_path("server.pfx"), "prefix-dev", &error);
    const bool server_context_ok = server_context->impl() != nullptr;
    if (!server_context_ok) {
        std::cout << "server TLS context error: " << error << "\n";
    }
    CHECK(server_context_ok);

    TcpSocket listener;
    std::string listen_error;
    const bool listener_ok = listener.open_listener(0, 4, &listen_error);
    CHECK(listener_ok);
    CHECK(listener.local_port() != 0);

    std::atomic<bool> server_ok{false};
    std::string server_error;
    std::thread server_thread([&]() {
        if (!listener.wait_readable(5000)) {
            server_error = "accept timeout";
            return;
        }
        auto accepted = listener.accept();
        if (!accepted.has_value()) {
            server_error = "accept failed";
            return;
        }
        TlsTransport tls(std::move(*accepted), server_context);
        if (!tls.handshake(5000, &server_error)) {
            return;
        }
        char buffer[128];
        std::size_t received = 0;
        int status = -1;
        for (int attempt = 0; attempt < 60 && status <= 0; ++attempt) {
            status = tls.recv_some(buffer, sizeof(buffer), 100, received);
        }
        if (status != 1) {
            server_error = "server recv failed status=" + std::to_string(status);
            return;
        }
        const std::string request(buffer, received);
        const std::string reply = "echo:" + request;
        if (!tls.send_all(reply.data(), reply.size())) {
            server_error = "server send failed";
            return;
        }
        server_ok = true;
    });

    TcpSocket client;
    std::string client_error;
    bool client_connected = client.connect("127.0.0.1", listener.local_port(), &client_error);
    auto client_context = std::make_shared<TlsClientContext>(cert_path("server.crt"), false, &client_error);
    const bool client_context_ok = client_context->impl() != nullptr;

    std::string handshake_error;
    bool handshake_ok = false;
    bool established = false;
    bool valid = false;
    std::string reply;
    const std::string message = "hello secure world";
    if (client_connected && client_context_ok) {
        TlsTransport tls(std::move(client), client_context, "localhost");
        handshake_ok = tls.handshake(5000, &handshake_error);
        established = tls.established();
        valid = tls.valid();
        if (handshake_ok) {
            const bool sent = tls.send_all(message.data(), message.size());
            if (!sent) {
                handshake_error = "client send failed";
            } else {
                char buffer[256];
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
                while (reply.size() < message.size() + 5 && std::chrono::steady_clock::now() < deadline) {
                    std::size_t received = 0;
                    const int status = tls.recv_some(buffer, sizeof(buffer), 200, received);
                    if (status == 1) {
                        reply.append(buffer, received);
                    } else if (status < 0) {
                        break;
                    }
                }
            }
        }
        tls.close();
    }
    server_thread.join();

    if (!handshake_ok) {
        std::cout << "client TLS error: " << handshake_error << " (connected=" << client_connected
                  << ", context=" << client_context_ok << ")\n";
    }
    if (!server_ok.load() && !server_error.empty()) {
        std::cout << "server TLS error: " << server_error << "\n";
    }
    CHECK(client_connected);
    CHECK(client_context_ok);
    CHECK(handshake_ok);
    CHECK(established);
    CHECK(valid);
    CHECK(reply == "echo:" + message);
    CHECK(server_ok.load());
}

TEST_CASE(tls_client_rejects_wrong_pinned_certificate) {
    // Build a second self-signed certificate for the pin-mismatch test by
    // modifying the base64 body of the test certificate into another valid DER.
    std::ifstream input(cert_path("server.crt"), std::ios::binary);
    CHECK(input.good());
    std::string pem((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    const std::size_t body_start = pem.find("MII");
    CHECK(body_start != std::string::npos);
    CHECK(pem.size() > body_start + 20);
    const std::size_t flip = body_start + 16;
    pem[flip] = (pem[flip] == 'A') ? 'B' : 'A';
    const std::string wrong_path = "tls_wrong_cert.pem";
    {
        std::ofstream output(wrong_path, std::ios::binary | std::ios::trunc);
        output << pem;
    }

    std::string error;
    auto server_context =
        std::make_shared<TlsServerContext>(cert_path("server.pfx"), "prefix-dev", &error);
    CHECK(server_context->impl() != nullptr);
    TcpSocket listener;
    CHECK(listener.open_listener(0, 4, &error));

    std::thread server_thread([&]() {
        if (!listener.wait_readable(5000)) {
            return;
        }
        auto accepted = listener.accept();
        if (!accepted.has_value()) {
            return;
        }
        TlsTransport tls(std::move(*accepted), server_context);
        std::string server_error;
        (void)tls.handshake(3000, &server_error);
    });

    TcpSocket client;
    CHECK(client.connect("127.0.0.1", listener.local_port(), &error));
    auto wrong_context = std::make_shared<TlsClientContext>(wrong_path, false, &error);

    bool rejected = false;
    std::string handshake_error;
    if (wrong_context->impl() == nullptr) {
        rejected = true; // modified PEM was rejected while decoding
        handshake_error = error;
    } else {
        TlsTransport tls(std::move(client), wrong_context, "localhost");
        if (!tls.handshake(3000, &handshake_error)) {
            rejected = true;
        }
    }
    if (!rejected) {
        std::cout << "wrong pinned certificate unexpectedly accepted\n";
    }
    CHECK(rejected);

    server_thread.join();
    std::remove(wrong_path.c_str());
}

#else

TEST_CASE(tls_not_built_returns_clear_error) {
    std::string error;
    TlsServerContext context("missing.pfx", "x", &error);
    CHECK(error.find("TLS support not built") != std::string::npos);
}

#endif
