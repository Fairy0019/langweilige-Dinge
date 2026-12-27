#include "test_framework.hpp"

#include "packet_runner/i18n.hpp"

#include <stdexcept>
#include <string>
#include <vector>

using namespace packet_runner;

namespace {

std::vector<std::string> init_args(std::vector<std::string> args) {
    std::vector<char*> pointers;
    pointers.reserve(args.size());
    for (std::string& arg : args) {
        pointers.push_back(arg.data());
    }
    return initialize_language(static_cast<int>(pointers.size()), pointers.data());
}

} // namespace

TEST_CASE(parse_language_accepts_aliases) {
    Language language = Language::English;
    CHECK(parse_language("en", language) && language == Language::English);
    CHECK(parse_language("English", language) && language == Language::English);
    CHECK(parse_language("zh", language) && language == Language::Chinese);
    CHECK(parse_language("CN", language) && language == Language::Chinese);
    CHECK(parse_language("zh-CN", language) && language == Language::Chinese);
    CHECK(parse_language("chinese", language) && language == Language::Chinese);
    CHECK(parse_language("中文", language) && language == Language::Chinese);
    CHECK(!parse_language("fr", language));
    CHECK(!parse_language("", language));
}

TEST_CASE(initialize_language_extracts_option_and_switches_tr) {
    set_language(Language::English);
    const std::vector<std::string> args = init_args({"prog", "--lang", "zh", "--seed", "7"});
    CHECK(language() == Language::Chinese);
    CHECK_EQ(args.size(), std::size_t{2});
    CHECK(args[0] == "--seed");
    CHECK(args[1] == "7");
    CHECK(std::string(tr("Hello", "你好")) == "你好");
    CHECK(std::string(language_code()) == "zh");

    const std::vector<std::string> args2 = init_args({"prog", "--lang=en", "--simulate", "10"});
    CHECK(language() == Language::English);
    CHECK_EQ(args2.size(), std::size_t{2});
    CHECK(std::string(tr("Hello", "你好")) == "Hello");
    CHECK(std::string(language_code()) == "en");

    bool threw = false;
    try {
        (void)init_args({"prog", "--lang", "fr"});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    CHECK(threw);
    set_language(Language::English);
}
