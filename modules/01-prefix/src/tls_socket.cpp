#include "prefix/tls_socket.hpp"

#if defined(PREFIX_HAS_TLS) && defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef SECURITY_WIN32
#define SECURITY_WIN32
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#include <wincrypt.h>
#include <security.h>
#include <sspi.h>
#include <schannel.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace prefix::net {
namespace {

using Clock = std::chrono::steady_clock;

Clock::time_point make_deadline(int timeout_ms) {
    return timeout_ms < 0 ? Clock::time_point::max()
                          : Clock::now() + std::chrono::milliseconds(timeout_ms);
}

int remaining_wait_ms(int timeout_ms, Clock::time_point deadline) {
    if (timeout_ms < 0) {
        return -1; // infinite
    }
    const auto remaining =
        std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
    if (remaining <= 0) {
        return 0;
    }
    return static_cast<int>(std::min<long long>(remaining, 1000));
}

std::string status_hex(SECURITY_STATUS status) {
    std::ostringstream out;
    out << "0x" << std::hex << static_cast<unsigned long>(status);
    return out.str();
}

bool read_file_bytes(const std::string& path, std::vector<BYTE>& out) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    return !out.empty();
}

bool pem_cert_to_der(const std::string& path, std::vector<BYTE>& der, std::string& error) {
    std::vector<BYTE> pem;
    if (!read_file_bytes(path, pem)) {
        error = "cannot read certificate file: " + path;
        return false;
    }
    const std::string text(pem.begin(), pem.end());
    DWORD der_size = 0;
    if (!CryptStringToBinaryA(text.c_str(), static_cast<DWORD>(text.size()), CRYPT_STRING_BASE64HEADER,
                              nullptr, &der_size, nullptr, nullptr) ||
        der_size == 0) {
        error = "cannot decode PEM certificate: " + path;
        return false;
    }
    der.resize(der_size);
    if (!CryptStringToBinaryA(text.c_str(), static_cast<DWORD>(text.size()), CRYPT_STRING_BASE64HEADER,
                              der.data(), &der_size, nullptr, nullptr)) {
        error = "cannot decode PEM certificate: " + path;
        return false;
    }
    der.resize(der_size);
    return true;
}

} // namespace

struct TlsServerContext::Impl {
    HCERTSTORE store = nullptr;
    PCCERT_CONTEXT cert = nullptr;
    CredHandle cred{};
    bool cred_valid = false;

    ~Impl() {
        if (cred_valid) {
            FreeCredentialsHandle(&cred);
        }
        if (cert != nullptr) {
            CertFreeCertificateContext(cert);
        }
        if (store != nullptr) {
            CertCloseStore(store, 0);
        }
    }
};

struct TlsClientContext::Impl {
    std::vector<BYTE> pinned_der;
    bool insecure = false;
    CredHandle cred{};
    bool cred_valid = false;

    ~Impl() {
        if (cred_valid) {
            FreeCredentialsHandle(&cred);
        }
    }
};

TlsServerContext::TlsServerContext(const std::string& pfx_file, const std::string& password,
                                   std::string* error) {
    auto impl = std::make_unique<Impl>();
    std::vector<BYTE> pfx;
    if (!read_file_bytes(pfx_file, pfx)) {
        if (error != nullptr) {
            *error = "cannot read PFX file: " + pfx_file;
        }
        return;
    }
    const std::wstring wide_password(password.begin(), password.end());
    CRYPT_DATA_BLOB blob{};
    blob.cbData = static_cast<DWORD>(pfx.size());
    blob.pbData = pfx.data();
    impl->store = PFXImportCertStore(&blob, wide_password.c_str(), 0);
    if (impl->store == nullptr) {
        if (error != nullptr) {
            *error = "PFXImportCertStore failed (Win32 error " + std::to_string(GetLastError()) + ")";
        }
        return;
    }
    impl->cert = CertFindCertificateInStore(impl->store, X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, 0,
                                            CERT_FIND_ANY, nullptr, nullptr);
    if (impl->cert == nullptr) {
        if (error != nullptr) {
            *error = "cannot find certificate in PFX file";
        }
        return;
    }

    SCHANNEL_CRED schannel{};
    schannel.dwVersion = SCHANNEL_CRED_VERSION;
    schannel.cCreds = 1;
    schannel.paCred = &impl->cert;
    schannel.grbitEnabledProtocols = SP_PROT_TLS1_2_SERVER;
    schannel.dwFlags = SCH_CRED_NO_DEFAULT_CREDS | SCH_CRED_NO_SYSTEM_MAPPER;
    TimeStamp expiry{};
    const SECURITY_STATUS status =
        AcquireCredentialsHandleA(nullptr, const_cast<SEC_CHAR*>(UNISP_NAME_A), SECPKG_CRED_INBOUND,
                                  nullptr, &schannel, nullptr, nullptr, &impl->cred, &expiry);
    if (status != SEC_E_OK) {
        if (error != nullptr) {
            *error = "AcquireCredentialsHandle(server) failed: " + status_hex(status);
        }
        return;
    }
    impl->cred_valid = true;
    impl_ = std::move(impl);
}

TlsServerContext::~TlsServerContext() = default;

TlsClientContext::TlsClientContext(const std::string& cert_pem_file, bool insecure,
                                   std::string* error) {
    auto impl = std::make_unique<Impl>();
    impl->insecure = insecure;
    if (!insecure) {
        std::string pin_error;
        if (!pem_cert_to_der(cert_pem_file, impl->pinned_der, pin_error)) {
            if (error != nullptr) {
                *error = pin_error;
            }
            return;
        }
    }

    SCHANNEL_CRED schannel{};
    schannel.dwVersion = SCHANNEL_CRED_VERSION;
    schannel.grbitEnabledProtocols = SP_PROT_TLS1_2_CLIENT;
    schannel.dwFlags = SCH_CRED_NO_DEFAULT_CREDS | SCH_CRED_MANUAL_CRED_VALIDATION;
    TimeStamp expiry{};
    const SECURITY_STATUS status =
        AcquireCredentialsHandleA(nullptr, const_cast<SEC_CHAR*>(UNISP_NAME_A), SECPKG_CRED_OUTBOUND,
                                  nullptr, &schannel, nullptr, nullptr, &impl->cred, &expiry);
    if (status != SEC_E_OK) {
        if (error != nullptr) {
            *error = "AcquireCredentialsHandle(client) failed: " + status_hex(status);
        }
        return;
    }
    impl->cred_valid = true;
    impl_ = std::move(impl);
}

TlsClientContext::~TlsClientContext() = default;

struct TlsTransport::Impl {
    std::shared_ptr<TlsServerContext> server_context;
    std::shared_ptr<TlsClientContext> client_context;
    std::string server_name;
    TcpSocket socket;
    CtxtHandle context{};
    bool context_valid = false;
    bool established = false;
    bool closed = false;
    SecPkgContext_StreamSizes sizes{};
    std::vector<std::uint8_t> raw;   // encrypted / handshake input buffer
    std::vector<std::uint8_t> plain; // decrypted bytes waiting to be returned

    ~Impl() {
        if (context_valid) {
            DeleteSecurityContext(&context);
        }
    }

    [[nodiscard]] CredHandle* credentials() {
        if (server_context && server_context->impl() != nullptr && server_context->impl()->cred_valid) {
            return &server_context->impl()->cred;
        }
        if (client_context && client_context->impl() != nullptr && client_context->impl()->cred_valid) {
            return &client_context->impl()->cred;
        }
        return nullptr;
    }

    int read_raw(int wait_ms) {
        char buffer[16384];
        std::size_t received = 0;
        const int status = socket.recv_some(buffer, sizeof(buffer), wait_ms, received);
        if (status == 1 && received > 0) {
            const auto* bytes = reinterpret_cast<const std::uint8_t*>(buffer);
            raw.insert(raw.end(), bytes, bytes + received);
        }
        return status;
    }

    void consume_extra(SecBuffer in_buffers[2]) {
        if (in_buffers[1].BufferType == SECBUFFER_EXTRA && in_buffers[1].pvBuffer != nullptr &&
            in_buffers[1].cbBuffer > 0) {
            const auto* bytes = static_cast<const std::uint8_t*>(in_buffers[1].pvBuffer);
            raw.assign(bytes, bytes + in_buffers[1].cbBuffer);
        } else {
            raw.clear();
        }
    }

    bool send_output_token(SecBuffer& token, std::string& error) {
        if (token.pvBuffer != nullptr && token.cbBuffer > 0) {
            const bool sent = socket.send_all(token.pvBuffer, token.cbBuffer);
            FreeContextBuffer(token.pvBuffer);
            token.pvBuffer = nullptr;
            token.cbBuffer = 0;
            if (!sent) {
                error = "failed to send TLS handshake token";
                return false;
            }
        } else if (token.pvBuffer != nullptr) {
            FreeContextBuffer(token.pvBuffer);
            token.pvBuffer = nullptr;
        }
        return true;
    }

    bool finish_handshake(std::string& error) {
        if (QueryContextAttributesA(&context, SECPKG_ATTR_STREAM_SIZES, &sizes) != SEC_E_OK) {
            error = "QueryContextAttributes(SECPKG_ATTR_STREAM_SIZES) failed";
            return false;
        }
        established = true;
        return true;
    }

    bool handshake_server(int timeout_ms, std::string& error) {
        CredHandle* cred = credentials();
        if (cred == nullptr) {
            error = "server TLS context not initialized";
            return false;
        }
        const Clock::time_point deadline = make_deadline(timeout_ms);
        const DWORD request_flags = ASC_REQ_SEQUENCE_DETECT | ASC_REQ_REPLAY_DETECT |
                                    ASC_REQ_CONFIDENTIALITY | ASC_REQ_STREAM | ASC_REQ_ALLOCATE_MEMORY;
        for (;;) {
            if (raw.empty()) {
                const int wait = remaining_wait_ms(timeout_ms, deadline);
                if (timeout_ms >= 0 && wait <= 0) {
                    error = "TLS handshake timed out";
                    return false;
                }
                const int read_status = read_raw(wait);
                if (read_status == 0) {
                    continue;
                }
                if (read_status < 0) {
                    error = "connection closed during TLS handshake";
                    return false;
                }
            }

            SecBuffer in_buffers[2]{};
            in_buffers[0].BufferType = SECBUFFER_TOKEN;
            in_buffers[0].pvBuffer = raw.data();
            in_buffers[0].cbBuffer = static_cast<unsigned long>(raw.size());
            in_buffers[1].BufferType = SECBUFFER_EMPTY;
            SecBufferDesc in_desc{SECBUFFER_VERSION, 2, in_buffers};
            SecBuffer out_token{};
            out_token.BufferType = SECBUFFER_TOKEN;
            SecBufferDesc out_desc{SECBUFFER_VERSION, 1, &out_token};
            ULONG attributes = 0;
            TimeStamp expiry{};

            CtxtHandle* existing = context_valid ? &context : nullptr;
            CtxtHandle* fresh = context_valid ? nullptr : &context;
            SECURITY_STATUS status = AcceptSecurityContext(cred, existing, &in_desc, request_flags,
                                                           SECURITY_NATIVE_DREP, fresh, &out_desc,
                                                           &attributes, &expiry);

            if (status == SEC_I_COMPLETE_NEEDED || status == SEC_I_COMPLETE_AND_CONTINUE) {
                context_valid = true;
                const SECURITY_STATUS complete_status = CompleteAuthToken(&context, &out_desc);
                if (complete_status != SEC_E_OK) {
                    if (out_token.pvBuffer != nullptr) {
                        FreeContextBuffer(out_token.pvBuffer);
                    }
                    error = "CompleteAuthToken failed: " + status_hex(complete_status);
                    return false;
                }
            }
            if (!send_output_token(out_token, error)) {
                return false;
            }

            if (status == SEC_E_INCOMPLETE_MESSAGE) {
                if (raw.size() > (1u << 20)) {
                    error = "TLS handshake input too large";
                    return false;
                }
                continue;
            }
            if (status == SEC_I_CONTINUE_NEEDED || status == SEC_I_COMPLETE_AND_CONTINUE) {
                context_valid = true;
                consume_extra(in_buffers);
                continue;
            }
            if (status == SEC_I_COMPLETE_NEEDED) {
                context_valid = true;
                consume_extra(in_buffers);
                return finish_handshake(error);
            }
            if (status == SEC_E_OK) {
                context_valid = true;
                consume_extra(in_buffers);
                return finish_handshake(error);
            }
            error = "AcceptSecurityContext failed: " + status_hex(status);
            return false;
        }
    }

    bool handshake_client(int timeout_ms, std::string& error) {
        CredHandle* cred = credentials();
        if (cred == nullptr || !client_context || client_context->impl() == nullptr) {
            error = "client TLS context not initialized";
            return false;
        }
        const std::wstring target(server_name.begin(), server_name.end());
        const DWORD request_flags = ISC_REQ_SEQUENCE_DETECT | ISC_REQ_REPLAY_DETECT |
                                    ISC_REQ_CONFIDENTIALITY | ISC_REQ_STREAM | ISC_REQ_ALLOCATE_MEMORY |
                                    ISC_REQ_MANUAL_CRED_VALIDATION;
        const Clock::time_point deadline = make_deadline(timeout_ms);
        bool first_call = true;

        for (;;) {
            SecBuffer in_buffers[2]{};
            SecBufferDesc in_desc{SECBUFFER_VERSION, 2, in_buffers};
            SecBufferDesc* in_desc_ptr = nullptr;
            if (!first_call) {
                if (raw.empty()) {
                    const int wait = remaining_wait_ms(timeout_ms, deadline);
                    if (timeout_ms >= 0 && wait <= 0) {
                        error = "TLS handshake timed out";
                        return false;
                    }
                    const int read_status = read_raw(wait);
                    if (read_status == 0) {
                        continue;
                    }
                    if (read_status < 0) {
                        error = "connection closed during TLS handshake";
                        return false;
                    }
                }
                in_buffers[0].BufferType = SECBUFFER_TOKEN;
                in_buffers[0].pvBuffer = raw.data();
                in_buffers[0].cbBuffer = static_cast<unsigned long>(raw.size());
                in_buffers[1].BufferType = SECBUFFER_EMPTY;
                in_desc_ptr = &in_desc;
            }

            SecBuffer out_token{};
            out_token.BufferType = SECBUFFER_TOKEN;
            SecBufferDesc out_desc{SECBUFFER_VERSION, 1, &out_token};
            ULONG attributes = 0;
            TimeStamp expiry{};
            CtxtHandle* existing = first_call ? nullptr : &context;
            CtxtHandle* fresh = first_call ? &context : nullptr;
            const SECURITY_STATUS status = InitializeSecurityContextW(
                cred, existing, const_cast<wchar_t*>(target.c_str()), request_flags, 0,
                SECURITY_NATIVE_DREP, in_desc_ptr, 0, fresh, &out_desc, &attributes, &expiry);
            const bool was_first = first_call;
            first_call = false;

            if (status == SEC_I_COMPLETE_NEEDED || status == SEC_I_COMPLETE_AND_CONTINUE) {
                context_valid = true;
                const SECURITY_STATUS complete_status = CompleteAuthToken(&context, &out_desc);
                if (complete_status != SEC_E_OK) {
                    if (out_token.pvBuffer != nullptr) {
                        FreeContextBuffer(out_token.pvBuffer);
                    }
                    error = "CompleteAuthToken failed: " + status_hex(complete_status);
                    return false;
                }
            }
            if (!send_output_token(out_token, error)) {
                return false;
            }

            if (status == SEC_E_INCOMPLETE_MESSAGE) {
                if (raw.size() > (1u << 20)) {
                    error = "TLS handshake input too large";
                    return false;
                }
                continue;
            }
            if (status == SEC_I_CONTINUE_NEEDED || status == SEC_I_COMPLETE_AND_CONTINUE) {
                context_valid = true;
                if (!was_first) {
                    consume_extra(in_buffers);
                }
                continue;
            }
            if (status == SEC_I_COMPLETE_NEEDED || status == SEC_E_OK) {
                context_valid = true;
                if (!was_first) {
                    consume_extra(in_buffers);
                } else {
                    raw.clear();
                }
                if (!client_context->impl()->insecure) {
                    PCCERT_CONTEXT server_cert = nullptr;
                    if (QueryContextAttributesA(&context, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &server_cert) !=
                            SEC_E_OK ||
                        server_cert == nullptr) {
                        error = "cannot read server certificate";
                        return false;
                    }
                    const std::vector<BYTE>& pin = client_context->impl()->pinned_der;
                    const bool match = server_cert->cbCertEncoded == pin.size() &&
                                       !pin.empty() &&
                                       std::memcmp(server_cert->pbCertEncoded, pin.data(), pin.size()) == 0;
                    CertFreeCertificateContext(server_cert);
                    if (!match) {
                        error = "server certificate does not match the pinned certificate";
                        return false;
                    }
                }
                return finish_handshake(error);
            }
            error = "InitializeSecurityContext failed: " + status_hex(status);
            return false;
        }
    }
};

TlsTransport::TlsTransport(TcpSocket socket, std::shared_ptr<TlsServerContext> context)
    : impl_(std::make_unique<Impl>()) {
    impl_->socket = std::move(socket);
    impl_->server_context = std::move(context);
}

TlsTransport::TlsTransport(TcpSocket socket, std::shared_ptr<TlsClientContext> context,
                           std::string server_name)
    : impl_(std::make_unique<Impl>()) {
    impl_->socket = std::move(socket);
    impl_->client_context = std::move(context);
    impl_->server_name = std::move(server_name);
}

TlsTransport::~TlsTransport() = default;

bool TlsTransport::handshake(int timeout_ms, std::string* error) {
    if (!impl_) {
        if (error != nullptr) {
            *error = "TLS transport not initialized";
        }
        return false;
    }
    if (impl_->established) {
        return true;
    }
    if (!impl_->socket.valid() || impl_->closed) {
        if (error != nullptr) {
            *error = "socket is not connected";
        }
        return false;
    }
    std::string local_error;
    const bool ok = impl_->client_context ? impl_->handshake_client(timeout_ms, local_error)
                                          : impl_->handshake_server(timeout_ms, local_error);
    if (!ok) {
        if (error != nullptr) {
            *error = local_error;
        }
        return false;
    }
    return true;
}

bool TlsTransport::established() const noexcept {
    return impl_ && impl_->established;
}

bool TlsTransport::valid() const noexcept {
    return impl_ && !impl_->closed && impl_->socket.valid();
}

void TlsTransport::close() noexcept {
    if (impl_) {
        impl_->closed = true;
        impl_->socket.close();
    }
}

bool TlsTransport::send_all(const void* data, std::size_t size) {
    if (!impl_ || !impl_->established || impl_->closed || !impl_->socket.valid()) {
        return false;
    }
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    std::size_t offset = 0;
    const std::size_t max_chunk = impl_->sizes.cbMaximumMessage;
    if (max_chunk == 0) {
        return false;
    }
    while (offset < size) {
        const std::size_t chunk = std::min(size - offset, max_chunk);
        std::vector<std::uint8_t> record(impl_->sizes.cbHeader + chunk + impl_->sizes.cbTrailer);
        std::memcpy(record.data() + impl_->sizes.cbHeader, bytes + offset, chunk);

        SecBuffer buffers[4]{};
        buffers[0].BufferType = SECBUFFER_STREAM_HEADER;
        buffers[0].pvBuffer = record.data();
        buffers[0].cbBuffer = impl_->sizes.cbHeader;
        buffers[1].BufferType = SECBUFFER_DATA;
        buffers[1].pvBuffer = record.data() + impl_->sizes.cbHeader;
        buffers[1].cbBuffer = static_cast<unsigned long>(chunk);
        buffers[2].BufferType = SECBUFFER_STREAM_TRAILER;
        buffers[2].pvBuffer = record.data() + impl_->sizes.cbHeader + chunk;
        buffers[2].cbBuffer = impl_->sizes.cbTrailer;
        buffers[3].BufferType = SECBUFFER_EMPTY;
        SecBufferDesc desc{SECBUFFER_VERSION, 4, buffers};
        if (EncryptMessage(&impl_->context, 0, &desc, 0) != SEC_E_OK) {
            return false;
        }
        const std::size_t total =
            static_cast<std::size_t>(buffers[0].cbBuffer) + buffers[1].cbBuffer + buffers[2].cbBuffer;
        if (!impl_->socket.send_all(record.data(), total)) {
            return false;
        }
        offset += chunk;
    }
    return true;
}

int TlsTransport::recv_some(char* buffer, std::size_t capacity, int timeout_ms, std::size_t& received) {
    received = 0;
    if (!impl_ || !impl_->established || impl_->closed || capacity == 0 || !impl_->socket.valid()) {
        return -1;
    }
    Impl& im = *impl_;
    const Clock::time_point deadline = make_deadline(timeout_ms);
    for (;;) {
        if (!im.plain.empty()) {
            const std::size_t count = std::min(capacity, im.plain.size());
            std::memcpy(buffer, im.plain.data(), count);
            im.plain.erase(im.plain.begin(), im.plain.begin() + static_cast<std::ptrdiff_t>(count));
            received = count;
            return 1;
        }

        if (!im.raw.empty()) {
            SecBuffer buffers[4]{};
            buffers[0].BufferType = SECBUFFER_DATA;
            buffers[0].pvBuffer = im.raw.data();
            buffers[0].cbBuffer = static_cast<unsigned long>(im.raw.size());
            for (int i = 1; i < 4; ++i) {
                buffers[i].BufferType = SECBUFFER_EMPTY;
            }
            SecBufferDesc desc{SECBUFFER_VERSION, 4, buffers};
            ULONG quality = 0;
            const SECURITY_STATUS status = DecryptMessage(&im.context, &desc, 0, &quality);
            if (status == SEC_E_OK) {
                std::vector<std::uint8_t> extra;
                for (int i = 0; i < 4; ++i) {
                    if (buffers[i].pvBuffer == nullptr || buffers[i].cbBuffer == 0) {
                        continue;
                    }
                    const auto* bytes = static_cast<const std::uint8_t*>(buffers[i].pvBuffer);
                    if (buffers[i].BufferType == SECBUFFER_DATA) {
                        im.plain.insert(im.plain.end(), bytes, bytes + buffers[i].cbBuffer);
                    } else if (buffers[i].BufferType == SECBUFFER_EXTRA) {
                        extra.assign(bytes, bytes + buffers[i].cbBuffer);
                    }
                }
                im.raw.swap(extra);
                continue;
            }
            if (status == SEC_E_INCOMPLETE_MESSAGE) {
                // read more ciphertext below
            } else {
                im.closed = true;
                return -1;
            }
        }

        if (im.raw.size() > (4u << 20)) {
            im.closed = true;
            return -1;
        }
        const int wait = remaining_wait_ms(timeout_ms, deadline);
        if (timeout_ms >= 0 && wait <= 0) {
            return 0;
        }
        char temp[16384];
        std::size_t got = 0;
        const int status = im.socket.recv_some(temp, sizeof(temp), wait, got);
        if (status == 0) {
            if (timeout_ms >= 0 && Clock::now() >= deadline) {
                return 0;
            }
            continue;
        }
        if (status < 0) {
            im.closed = true;
            return -1;
        }
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(temp);
        im.raw.insert(im.raw.end(), bytes, bytes + got);
    }
}

} // namespace prefix::net

#endif // PREFIX_HAS_TLS && _WIN32
