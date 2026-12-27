#include "test_framework.hpp"

#include "prefix/i18n.hpp"
#include "prefix/level.hpp"
#include "prefix/stats.hpp"
#include "prefix/vlsm.hpp"

#include <stdexcept>
#include <string>
#include <vector>

using namespace prefix;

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

TEST_CASE(language_parsing_accepts_english_and_chinese_aliases) {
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

TEST_CASE(initialize_language_extracts_lang_option) {
    set_language(Language::English);
    const std::vector<std::string> args = init_args({"prog", "--lang", "zh", "file.net", "--auto"});
    CHECK(language() == Language::Chinese);
    CHECK_EQ(args.size(), std::size_t{2});
    CHECK(args[0] == "file.net");
    CHECK(args[1] == "--auto");
    CHECK(std::string(tr("Hello", "你好")) == "你好");

    const std::vector<std::string> args2 = init_args({"prog", "--lang=en", "--help"});
    CHECK(language() == Language::English);
    CHECK_EQ(args2.size(), std::size_t{1});
    CHECK(args2[0] == "--help");
    CHECK(std::string(tr("Hello", "你好")) == "Hello");

    bool threw = false;
    try {
        (void)init_args({"prog", "--lang", "fr"});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    CHECK(threw);

    threw = false;
    try {
        (void)init_args({"prog", "--lang"});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    CHECK(threw);
    set_language(Language::English);
}

TEST_CASE(chinese_library_output_and_restore_english) {
    const Level level = parse_level(default_level_text());
    const VlsmSolution solution = solve_vlsm(level);
    std::vector<Allocation> allocations;
    for (const SubnetAllocation& allocation : solution.allocations) {
        allocations.push_back(Allocation{allocation.subnet, allocation.prefix});
    }

    set_language(Language::Chinese);
    const std::string chinese_score = format_score(score_plan(level, allocations));
    CHECK(chinese_score.find("有效") != std::string::npos);
    CHECK(chinese_score.find("得分") != std::string::npos);
    const std::string chinese_tree = format_plan_tree(level, allocations);
    CHECK(chinese_tree.find("[聚合路由]") != std::string::npos);
    Stats stats;
    stats.sent = 1;
    stats.record_delivery(1.0, 1);
    const std::string chinese_stats = format_stats(stats);
    CHECK(chinese_stats.find("已送达") != std::string::npos);

    set_language(Language::English);
    const std::string english_score = format_score(score_plan(level, allocations));
    CHECK(english_score.find("Valid") != std::string::npos);
    CHECK(format_plan_tree(level, allocations).find("[aggregated route]") != std::string::npos);
    CHECK(format_stats(stats).find("Delivered") != std::string::npos);
}
