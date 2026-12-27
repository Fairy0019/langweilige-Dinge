#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace prefix {

struct UserCredential {
    std::string salt_hex;
    std::string hash_hex;
    std::uint32_t iterations = 10000;
};

using UserStore = std::map<std::string, UserCredential>;

// PBKDF2-HMAC-SHA256 credential with a random 16-byte salt and a 32-byte hash.
UserCredential create_credential(std::string_view password, std::uint32_t iterations = 10000);
bool verify_password(const UserCredential& credential, std::string_view password);

bool valid_username(std::string_view name);

// users file lines: name:salt_hex:hash_hex:iterations ('#' comments allowed)
std::string encode_user_line(const std::string& name, const UserCredential& credential);
std::optional<std::pair<std::string, UserCredential>> parse_user_line(std::string_view line);

bool load_users_file(const std::string& path, UserStore& users, std::string* error = nullptr);
bool save_users_file(const std::string& path, const UserStore& users, std::string* error = nullptr);
bool add_user(UserStore& users, const std::string& name, std::string_view password,
              std::uint32_t iterations = 10000, std::string* error = nullptr);

} // namespace prefix
