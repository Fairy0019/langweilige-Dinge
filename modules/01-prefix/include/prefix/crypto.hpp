#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prefix {

// Pure C++ SHA-256 / HMAC-SHA256 / PBKDF2-HMAC-SHA256 helpers used for
// password credentials and token generation in the local learning server.
// They are not a substitute for a reviewed crypto library for production.
std::vector<std::uint8_t> sha256(const std::uint8_t* data, std::size_t size);
std::vector<std::uint8_t> sha256(std::string_view text);

std::vector<std::uint8_t> hmac_sha256(const std::uint8_t* key, std::size_t key_size,
                                      const std::uint8_t* data, std::size_t data_size);
std::vector<std::uint8_t> hmac_sha256(std::string_view key, std::string_view data);

std::vector<std::uint8_t> pbkdf2_hmac_sha256(std::string_view password, const std::uint8_t* salt,
                                             std::size_t salt_size, std::uint32_t iterations,
                                             std::size_t derived_key_size);
std::vector<std::uint8_t> pbkdf2_hmac_sha256(std::string_view password, std::string_view salt,
                                             std::uint32_t iterations, std::size_t derived_key_size);

std::string to_hex(const std::uint8_t* data, std::size_t size);
std::string to_hex(const std::vector<std::uint8_t>& data);
std::optional<std::vector<std::uint8_t>> from_hex(std::string_view hex);

bool constant_time_equal(const std::uint8_t* a, const std::uint8_t* b, std::size_t size);
bool constant_time_equal(std::string_view a, std::string_view b);

// Cryptographically seeded random bytes rendered as lowercase hex.
std::string secure_random_hex(std::size_t byte_count);

} // namespace prefix
