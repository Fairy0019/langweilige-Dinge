#include "prefix/i18n.hpp"

#include <cstddef>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace prefix {
namespace {

Language g_language = Language::English;

std::string to_lower_ascii(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char ch : text) {
        if (ch >= 'A' && ch <= 'Z') {
            out.push_back(static_cast<char>(ch - 'A' + 'a'));
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

std::string read_env(const char* name) {
#ifdef _WIN32
    char* buffer = nullptr;
    std::size_t size = 0;
    if (_dupenv_s(&buffer, &size, name) != 0 || buffer == nullptr) {
        return {};
    }
    std::string value(buffer);
    std::free(buffer);
    return value;
#else
    const char* value = std::getenv(name);
    return value != nullptr ? std::string(value) : std::string();
#endif
}

bool system_prefers_chinese() {
#ifdef _WIN32
    const LANGID lang_id = GetUserDefaultUILanguage();
    return PRIMARYLANGID(lang_id) == LANG_CHINESE;
#else
    for (const char* name : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
        const char* value = std::getenv(name);
        if (value != nullptr && to_lower_ascii(value).rfind("zh", 0) == 0) {
            return true;
        }
    }
    return false;
#endif
}

} // namespace

Language language() noexcept {
    return g_language;
}

void set_language(Language language_value) noexcept {
    g_language = language_value;
}

const char* tr(const char* english, const char* chinese) noexcept {
    return g_language == Language::Chinese ? chinese : english;
}

bool parse_language(std::string_view text, Language& out) noexcept {
    const std::string lower = to_lower_ascii(text);
    if (lower == "en" || lower == "english") {
        out = Language::English;
        return true;
    }
    if (lower == "zh" || lower == "cn" || lower == "zh-cn" || lower == "zh_cn" || lower == "chinese" ||
        text == "中文") {
        out = Language::Chinese;
        return true;
    }
    return false;
}

const char* language_code() noexcept {
    return g_language == Language::Chinese ? "zh" : "en";
}

std::vector<std::string> initialize_language(int argc, char** argv) {
    std::vector<std::string> args;
    args.reserve(argc > 1 ? static_cast<std::size_t>(argc - 1) : 0);
    bool option_found = false;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--lang") {
            if (i + 1 >= argc) {
                throw std::invalid_argument("--lang requires a value: en or zh");
            }
            Language parsed = Language::English;
            if (!parse_language(argv[++i], parsed)) {
                throw std::invalid_argument(std::string("unsupported language: ") + argv[i] +
                                            " (use en or zh)");
            }
            g_language = parsed;
            option_found = true;
        } else if (arg.rfind("--lang=", 0) == 0) {
            Language parsed = Language::English;
            const std::string value = arg.substr(7);
            if (!parse_language(value, parsed)) {
                throw std::invalid_argument("unsupported language: " + value + " (use en or zh)");
            }
            g_language = parsed;
            option_found = true;
        } else {
            args.push_back(arg);
        }
    }
    if (option_found) {
        return args;
    }
    const std::string env_lang = read_env("PREFIX_LANG");
    if (!env_lang.empty()) {
        Language parsed = Language::English;
        if (parse_language(env_lang, parsed)) {
            g_language = parsed;
            return args;
        }
    }
    g_language = system_prefers_chinese() ? Language::Chinese : Language::English;
    return args;
}

void setup_console_utf8() noexcept {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
}

} // namespace prefix
