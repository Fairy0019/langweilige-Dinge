#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace packet_runner {

enum class Language { English, Chinese };

// Task 02 has its own small i18n helper so the module stays self-contained.
[[nodiscard]] Language language() noexcept;
void set_language(Language value) noexcept;
[[nodiscard]] const char* tr(const char* english, const char* chinese) noexcept;
[[nodiscard]] bool parse_language(std::string_view text, Language& out) noexcept;
[[nodiscard]] const char* language_code() noexcept;

// Removes --lang <en|zh> / --lang=<en|zh> from argv. Priority:
// --lang option > PREFIX_LANG env > system UI language (Chinese -> zh).
std::vector<std::string> initialize_language(int argc, char** argv);
void setup_console_utf8() noexcept;

} // namespace packet_runner
