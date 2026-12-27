#include "prefix/crypto.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace prefix {
namespace {

constexpr std::uint32_t kRoundConstants[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u,
    0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu,
    0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu,
    0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau, 0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu,
    0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
    0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u, 0x19a4c116u,
    0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u,
    0xc67178f2u};

std::uint32_t rotr(std::uint32_t value, std::uint32_t count) noexcept {
    return (value >> count) | (value << (32u - count));
}

class Sha256 {
public:
    void update(const std::uint8_t* data, std::size_t size) {
        bit_count_ += static_cast<std::uint64_t>(size) * 8u;
        while (size > 0) {
            const std::size_t space = 64 - buffer_size_;
            const std::size_t take = size < space ? size : space;
            for (std::size_t i = 0; i < take; ++i) {
                buffer_[buffer_size_ + i] = data[i];
            }
            buffer_size_ += take;
            data += take;
            size -= take;
            if (buffer_size_ == 64) {
                transform(buffer_);
                buffer_size_ = 0;
            }
        }
    }

    std::array<std::uint8_t, 32> finish() {
        const std::uint64_t total_bits = bit_count_;
        buffer_[buffer_size_++] = 0x80u;
        if (buffer_size_ > 56) {
            while (buffer_size_ < 64) {
                buffer_[buffer_size_++] = 0;
            }
            transform(buffer_);
            buffer_size_ = 0;
        }
        while (buffer_size_ < 56) {
            buffer_[buffer_size_++] = 0;
        }
        for (int shift = 56; shift >= 0; shift -= 8) {
            buffer_[buffer_size_++] = static_cast<std::uint8_t>((total_bits >> shift) & 0xFFu);
        }
        transform(buffer_);
        std::array<std::uint8_t, 32> digest{};
        for (std::size_t i = 0; i < 8; ++i) {
            digest[i * 4 + 0] = static_cast<std::uint8_t>((state_[i] >> 24) & 0xFFu);
            digest[i * 4 + 1] = static_cast<std::uint8_t>((state_[i] >> 16) & 0xFFu);
            digest[i * 4 + 2] = static_cast<std::uint8_t>((state_[i] >> 8) & 0xFFu);
            digest[i * 4 + 3] = static_cast<std::uint8_t>(state_[i] & 0xFFu);
        }
        return digest;
    }

private:
    void transform(const std::uint8_t block[64]) {
        std::uint32_t w[64];
        for (std::size_t i = 0; i < 16; ++i) {
            w[i] = (static_cast<std::uint32_t>(block[i * 4]) << 24) |
                   (static_cast<std::uint32_t>(block[i * 4 + 1]) << 16) |
                   (static_cast<std::uint32_t>(block[i * 4 + 2]) << 8) |
                   static_cast<std::uint32_t>(block[i * 4 + 3]);
        }
        for (std::size_t i = 16; i < 64; ++i) {
            const std::uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const std::uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }

        std::uint32_t a = state_[0];
        std::uint32_t b = state_[1];
        std::uint32_t c = state_[2];
        std::uint32_t d = state_[3];
        std::uint32_t e = state_[4];
        std::uint32_t f = state_[5];
        std::uint32_t g = state_[6];
        std::uint32_t h = state_[7];
        for (std::size_t i = 0; i < 64; ++i) {
            const std::uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const std::uint32_t ch = (e & f) ^ (~e & g);
            const std::uint32_t temp1 = h + s1 + ch + kRoundConstants[i] + w[i];
            const std::uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temp2 = s0 + maj;
            h = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }
        state_[0] += a;
        state_[1] += b;
        state_[2] += c;
        state_[3] += d;
        state_[4] += e;
        state_[5] += f;
        state_[6] += g;
        state_[7] += h;
    }

    std::uint32_t state_[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                               0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    std::uint64_t bit_count_ = 0;
    std::uint8_t buffer_[64]{};
    std::size_t buffer_size_ = 0;
};

} // namespace

std::vector<std::uint8_t> sha256(const std::uint8_t* data, std::size_t size) {
    Sha256 hasher;
    hasher.update(data, size);
    const std::array<std::uint8_t, 32> digest = hasher.finish();
    return std::vector<std::uint8_t>(digest.begin(), digest.end());
}

std::vector<std::uint8_t> sha256(std::string_view text) {
    return sha256(reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
}

std::vector<std::uint8_t> hmac_sha256(const std::uint8_t* key, std::size_t key_size,
                                      const std::uint8_t* data, std::size_t data_size) {
    constexpr std::size_t kBlockSize = 64;
    std::vector<std::uint8_t> normalized_key(key, key + key_size);
    if (normalized_key.size() > kBlockSize) {
        normalized_key = sha256(key, key_size);
    }
    normalized_key.resize(kBlockSize, 0);

    std::vector<std::uint8_t> inner_pad(kBlockSize);
    std::vector<std::uint8_t> outer_pad(kBlockSize);
    for (std::size_t i = 0; i < kBlockSize; ++i) {
        inner_pad[i] = static_cast<std::uint8_t>(normalized_key[i] ^ 0x36u);
        outer_pad[i] = static_cast<std::uint8_t>(normalized_key[i] ^ 0x5cu);
    }

    Sha256 inner;
    inner.update(inner_pad.data(), inner_pad.size());
    inner.update(data, data_size);
    const std::array<std::uint8_t, 32> inner_digest = inner.finish();

    Sha256 outer;
    outer.update(outer_pad.data(), outer_pad.size());
    outer.update(inner_digest.data(), inner_digest.size());
    const std::array<std::uint8_t, 32> outer_digest = outer.finish();
    return std::vector<std::uint8_t>(outer_digest.begin(), outer_digest.end());
}

std::vector<std::uint8_t> hmac_sha256(std::string_view key, std::string_view data) {
    return hmac_sha256(reinterpret_cast<const std::uint8_t*>(key.data()), key.size(),
                       reinterpret_cast<const std::uint8_t*>(data.data()), data.size());
}

std::vector<std::uint8_t> pbkdf2_hmac_sha256(std::string_view password, const std::uint8_t* salt,
                                             std::size_t salt_size, std::uint32_t iterations,
                                             std::size_t derived_key_size) {
    if (iterations == 0 || derived_key_size == 0) {
        throw std::invalid_argument("PBKDF2 requires iterations >= 1 and derived key size >= 1");
    }
    const auto* password_bytes = reinterpret_cast<const std::uint8_t*>(password.data());
    const std::size_t password_size = password.size();
    std::vector<std::uint8_t> output;
    output.reserve(derived_key_size);
    std::vector<std::uint8_t> block_input(salt_size + 4);
    for (std::size_t i = 0; i < salt_size; ++i) {
        block_input[i] = salt[i];
    }

    std::uint32_t block_index = 1;
    while (output.size() < derived_key_size) {
        block_input[salt_size + 0] = static_cast<std::uint8_t>((block_index >> 24) & 0xFFu);
        block_input[salt_size + 1] = static_cast<std::uint8_t>((block_index >> 16) & 0xFFu);
        block_input[salt_size + 2] = static_cast<std::uint8_t>((block_index >> 8) & 0xFFu);
        block_input[salt_size + 3] = static_cast<std::uint8_t>(block_index & 0xFFu);

        std::vector<std::uint8_t> u =
            hmac_sha256(password_bytes, password_size, block_input.data(), block_input.size());
        std::vector<std::uint8_t> t = u;
        for (std::uint32_t round = 1; round < iterations; ++round) {
            u = hmac_sha256(password_bytes, password_size, u.data(), u.size());
            for (std::size_t j = 0; j < t.size(); ++j) {
                t[j] = static_cast<std::uint8_t>(t[j] ^ u[j]);
            }
        }
        const std::size_t remaining = derived_key_size - output.size();
        const std::size_t take = remaining < t.size() ? remaining : t.size();
        output.insert(output.end(), t.begin(), t.begin() + static_cast<std::ptrdiff_t>(take));
        ++block_index;
    }
    return output;
}

std::vector<std::uint8_t> pbkdf2_hmac_sha256(std::string_view password, std::string_view salt,
                                             std::uint32_t iterations, std::size_t derived_key_size) {
    return pbkdf2_hmac_sha256(password, reinterpret_cast<const std::uint8_t*>(salt.data()), salt.size(),
                              iterations, derived_key_size);
}

std::string to_hex(const std::uint8_t* data, std::size_t size) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string out;
    out.reserve(size * 2);
    for (std::size_t i = 0; i < size; ++i) {
        out.push_back(kDigits[(data[i] >> 4) & 0xFu]);
        out.push_back(kDigits[data[i] & 0xFu]);
    }
    return out;
}

std::string to_hex(const std::vector<std::uint8_t>& data) {
    return to_hex(data.data(), data.size());
}

std::optional<std::vector<std::uint8_t>> from_hex(std::string_view hex) {
    if (hex.size() % 2 != 0) {
        return std::nullopt;
    }
    auto nibble = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') {
            return ch - '0';
        }
        if (ch >= 'a' && ch <= 'f') {
            return ch - 'a' + 10;
        }
        if (ch >= 'A' && ch <= 'F') {
            return ch - 'A' + 10;
        }
        return -1;
    };
    std::vector<std::uint8_t> out;
    out.reserve(hex.size() / 2);
    for (std::size_t i = 0; i < hex.size(); i += 2) {
        const int high = nibble(hex[i]);
        const int low = nibble(hex[i + 1]);
        if (high < 0 || low < 0) {
            return std::nullopt;
        }
        out.push_back(static_cast<std::uint8_t>((high << 4) | low));
    }
    return out;
}

bool constant_time_equal(const std::uint8_t* a, const std::uint8_t* b, std::size_t size) {
    std::uint8_t difference = 0;
    for (std::size_t i = 0; i < size; ++i) {
        difference = static_cast<std::uint8_t>(difference | (a[i] ^ b[i]));
    }
    return difference == 0;
}

bool constant_time_equal(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) {
        return false;
    }
    return constant_time_equal(reinterpret_cast<const std::uint8_t*>(a.data()),
                               reinterpret_cast<const std::uint8_t*>(b.data()), a.size());
}

std::string secure_random_hex(std::size_t byte_count) {
    std::random_device random;
    std::uniform_int_distribution<unsigned> distribution(0, 255);
    std::vector<std::uint8_t> bytes(byte_count);
    for (std::uint8_t& byte : bytes) {
        byte = static_cast<std::uint8_t>(distribution(random));
    }
    return to_hex(bytes);
}

} // namespace prefix
