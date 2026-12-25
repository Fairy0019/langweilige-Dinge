#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace prefix {

// DNS-style domain tree. Names are stored right-to-left (root -> TLD -> ...
// -> host), i.e. labels are reversed before insertion. Lookup is
// case-insensitive and accepts one trailing dot.
//
// Supported records:
//   - exact names: "www.example.com"
//   - wildcard names: "*.example.com" (wildcard must be the whole leftmost label)
//
// resolve(name) tries the exact name first, then "*.parent" from the most
// specific parent suffix up to the root wildcard "*".
template <class T>
class DomainTree {
public:
    void insert(std::string_view name, const T& value) {
        const std::vector<std::string> labels = split_labels(name, true);
        Node* node = &root_;
        for (auto it = labels.rbegin(); it != labels.rend(); ++it) {
            node = &node->children[*it];
        }
        if (!node->value.has_value()) {
            ++entries_;
        }
        node->value = value;
    }

    [[nodiscard]] std::optional<T> exact_lookup(std::string_view name) const {
        const std::vector<std::string> labels = split_labels(name, false);
        const Node* node = find_node(labels);
        if (node == nullptr || !node->value.has_value()) {
            return std::nullopt;
        }
        return node->value;
    }

    [[nodiscard]] std::optional<T> resolve(std::string_view name) const {
        const std::vector<std::string> labels = split_labels(name, false);
        const Node* exact = find_node(labels);
        if (exact != nullptr && exact->value.has_value()) {
            return exact->value;
        }
        // Try wildcard records from the most specific parent suffix outwards.
        for (std::size_t dropped = 1; dropped <= labels.size(); ++dropped) {
            std::vector<std::string> wildcard;
            wildcard.reserve(labels.size() - dropped + 1);
            wildcard.push_back("*");
            for (std::size_t i = dropped; i < labels.size(); ++i) {
                wildcard.push_back(labels[i]);
            }
            const Node* node = find_node(wildcard);
            if (node != nullptr && node->value.has_value()) {
                return node->value;
            }
        }
        return std::nullopt;
    }

    bool erase(std::string_view name) {
        const std::vector<std::string> labels = split_labels(name, true);
        Node* node = &root_;
        for (auto it = labels.rbegin(); it != labels.rend(); ++it) {
            const auto found = node->children.find(*it);
            if (found == node->children.end()) {
                return false;
            }
            node = &found->second;
        }
        if (!node->value.has_value()) {
            return false;
        }
        node->value.reset();
        --entries_;
        return true;
    }

    [[nodiscard]] std::size_t size() const noexcept { return entries_; }
    [[nodiscard]] bool empty() const noexcept { return entries_ == 0; }

    void clear() {
        root_ = Node{};
        entries_ = 0;
    }

private:
    struct Node {
        std::map<std::string, Node> children;
        std::optional<T> value;
    };

    static std::string to_lower(std::string_view text) {
        std::string result;
        result.reserve(text.size());
        for (const char ch : text) {
            if (ch >= 'A' && ch <= 'Z') {
                result.push_back(static_cast<char>(ch - 'A' + 'a'));
            } else {
                result.push_back(ch);
            }
        }
        return result;
    }

    static std::vector<std::string> split_labels(std::string_view name, bool allow_wildcard) {
        std::string normalized = to_lower(name);
        if (!normalized.empty() && normalized.back() == '.') {
            normalized.pop_back();
        }
        if (normalized.empty() || normalized.size() > 253) {
            throw std::invalid_argument("invalid domain name: " + std::string(name));
        }
        std::vector<std::string> labels;
        std::size_t start = 0;
        while (start <= normalized.size()) {
            const std::size_t dot = normalized.find('.', start);
            const std::size_t end = dot == std::string::npos ? normalized.size() : dot;
            std::string label = normalized.substr(start, end - start);
            if (label.empty() || label.size() > 63) {
                throw std::invalid_argument("invalid domain name: " + std::string(name));
            }
            if (label == "*") {
                if (!allow_wildcard || start != 0) {
                    throw std::invalid_argument("invalid wildcard domain name: " + std::string(name));
                }
            } else {
                for (const char ch : label) {
                    const bool valid = (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
                                       ch == '-' || ch == '_';
                    if (!valid) {
                        throw std::invalid_argument("invalid domain name: " + std::string(name));
                    }
                }
            }
            labels.push_back(std::move(label));
            if (dot == std::string::npos) {
                break;
            }
            start = dot + 1;
        }
        return labels;
    }

    [[nodiscard]] const Node* find_node(const std::vector<std::string>& labels) const {
        const Node* node = &root_;
        for (auto it = labels.rbegin(); it != labels.rend(); ++it) {
            const auto found = node->children.find(*it);
            if (found == node->children.end()) {
                return nullptr;
            }
            node = &found->second;
        }
        return node;
    }

    Node root_;
    std::size_t entries_ = 0;
};

} // namespace prefix
