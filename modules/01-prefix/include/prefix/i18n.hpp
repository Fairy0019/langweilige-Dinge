#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace prefix {

enum class Language { English, Chinese };

// Library default is English so tests and programmatic output stay stable.
// CLI entry points call initialize_language() to select English/Chinese.
[[nodiscard]] Language language() noexcept;
void set_language(Language language) noexcept;
[[nodiscard]] const char* tr(const char* english, const char* chinese) noexcept;

[[nodiscard]] bool parse_language(std::string_view text, Language& out) noexcept;
[[nodiscard]] const char* language_code() noexcept;

// Removes --lang <en|zh> / --lang=<en|zh> from argv and returns the remaining
// arguments. Priority: --lang option > PREFIX_LANG env > system UI language.
// Throws std::invalid_argument when --lang has a missing/unsupported value.
std::vector<std::string> initialize_language(int argc, char** argv);

// Switches the Windows console to UTF-8 so Chinese text renders correctly.
void setup_console_utf8() noexcept;

} // namespace prefix
