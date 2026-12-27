#include "prefix/auth.hpp"

#include "prefix/crypto.hpp"

#include <cctype>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace prefix {
namespace {

std::string_view trim(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0) {
        text.remove_suffix(1);
    }
    return text;
}

bool parse_u32(std::string_view text, std::uint32_t& out) {
    if (text.empty()) {
        return false;
    }
    for (const char ch : text) {
        if (ch < '0' || ch > '9') {
            return false;
        }
    }
    const std::string copy(text);
    char* end = nullptr;
    errno = 0;
    const unsigned long value = std::strtoul(copy.c_str(), &end, 10);
    if (errno == ERANGE || end != copy.c_str() + copy.size() || value == 0 || value > 10000000UL) {
        return false;
    }
    out = static_cast<std::uint32_t>(value);
    return true;
}

} // namespace

bool valid_username(std::string_view name) {
    if (name.empty() || name.size() > 24) {
        return false;
    }
    for (const char ch : name) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                        (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
        if (!ok) {
            return false;
        }
    }
    return true;
}

UserCredential create_credential(std::string_view password, std::uint32_t iterations) {
    if (iterations == 0) {
        throw std::invalid_argument("PBKDF2 iterations must be positive");
    }
    const std::vector<std::uint8_t> salt = from_hex(secure_random_hex(16)).value();
    const std::vector<std::uint8_t> hash = pbkdf2_hmac_sha256(password, salt.data(), salt.size(), iterations, 32);
    UserCredential credential;
    credential.salt_hex = to_hex(salt);
    credential.hash_hex = to_hex(hash);
    credential.iterations = iterations;
    return credential;
}

bool verify_password(const UserCredential& credential, std::string_view password) {
    if (credential.iterations == 0) {
        return false;
    }
    const std::optional<std::vector<std::uint8_t>> salt = from_hex(credential.salt_hex);
    const std::optional<std::vector<std::uint8_t>> expected = from_hex(credential.hash_hex);
    if (!salt.has_value() || !expected.has_value() || expected->empty()) {
        return false;
    }
    const std::vector<std::uint8_t> actual =
        pbkdf2_hmac_sha256(password, salt->data(), salt->size(), credential.iterations, expected->size());
    return constant_time_equal(actual.data(), expected->data(), expected->size());
}

std::string encode_user_line(const std::string& name, const UserCredential& credential) {
    return name + ":" + credential.salt_hex + ":" + credential.hash_hex + ":" +
           std::to_string(credential.iterations);
}

std::optional<std::pair<std::string, UserCredential>> parse_user_line(std::string_view line) {
    line = trim(line);
    if (line.empty() || line.front() == '#') {
        return std::nullopt;
    }
    const std::size_t first = line.find(':');
    if (first == std::string_view::npos) {
        return std::nullopt;
    }
    const std::size_t second = line.find(':', first + 1);
    if (second == std::string_view::npos) {
        return std::nullopt;
    }
    const std::size_t third = line.find(':', second + 1);
    if (third == std::string_view::npos) {
        return std::nullopt;
    }
    const std::string name(line.substr(0, first));
    const std::string salt_hex(line.substr(first + 1, second - first - 1));
    const std::string hash_hex(line.substr(second + 1, third - second - 1));
    std::uint32_t iterations = 0;
    if (!valid_username(name) || !parse_u32(line.substr(third + 1), iterations)) {
        return std::nullopt;
    }
    if (!from_hex(salt_hex).has_value() || !from_hex(hash_hex).has_value()) {
        return std::nullopt;
    }
    UserCredential credential;
    credential.salt_hex = salt_hex;
    credential.hash_hex = hash_hex;
    credential.iterations = iterations;
    return std::make_pair(name, credential);
}

bool load_users_file(const std::string& path, UserStore& users, std::string* error) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        if (error != nullptr) {
            *error = "cannot open users file: " + path;
        }
        return false;
    }
    UserStore loaded;
    std::string line;
    int line_number = 0;
    while (std::getline(input, line)) {
        ++line_number;
        const std::string_view view = trim(line);
        if (view.empty() || view.front() == '#') {
            continue;
        }
        const auto parsed = parse_user_line(view);
        if (!parsed.has_value()) {
            if (error != nullptr) {
                *error = "invalid users file line " + std::to_string(line_number);
            }
            return false;
        }
        if (loaded.find(parsed->first) != loaded.end()) {
            if (error != nullptr) {
                *error = "duplicate user '" + parsed->first + "' in users file";
            }
            return false;
        }
        loaded.emplace(parsed->first, parsed->second);
    }
    users = std::move(loaded);
    return true;
}

bool save_users_file(const std::string& path, const UserStore& users, std::string* error) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        if (error != nullptr) {
            *error = "cannot write users file: " + path;
        }
        return false;
    }
    output << "# name:salt_hex:hash_hex:iterations (PBKDF2-HMAC-SHA256)\n";
    for (const auto& entry : users) {
        output << encode_user_line(entry.first, entry.second) << "\n";
    }
    if (!output) {
        if (error != nullptr) {
            *error = "failed while writing users file: " + path;
        }
        return false;
    }
    return true;
}

bool add_user(UserStore& users, const std::string& name, std::string_view password,
              std::uint32_t iterations, std::string* error) {
    if (!valid_username(name)) {
        if (error != nullptr) {
            *error = "invalid user name (use 1-24 chars: letters, digits, '_' or '-')";
        }
        return false;
    }
    if (password.empty()) {
        if (error != nullptr) {
            *error = "password must not be empty";
        }
        return false;
    }
    if (iterations == 0) {
        if (error != nullptr) {
            *error = "iterations must be positive";
        }
        return false;
    }
    if (users.find(name) != users.end()) {
        if (error != nullptr) {
            *error = "user already exists: " + name;
        }
        return false;
    }
    users.emplace(name, create_credential(password, iterations));
    return true;
}

} // namespace prefix
