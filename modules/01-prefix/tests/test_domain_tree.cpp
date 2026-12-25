#include "test_framework.hpp"

#include "prefix/domain_tree.hpp"

#include <stdexcept>
#include <string>

using namespace prefix;

namespace {

template <class Function>
bool throws_invalid_argument(Function&& function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

} // namespace

TEST_CASE(domain_tree_exact_lookup_is_case_insensitive) {
    DomainTree<std::string> tree;
    CHECK(tree.empty());

    tree.insert("Example.COM.", "ip-1");
    CHECK_EQ(tree.size(), std::size_t{1});
    CHECK(tree.exact_lookup("example.com").has_value());
    CHECK(*tree.exact_lookup("example.com") == "ip-1");
    CHECK(*tree.exact_lookup("EXAMPLE.com.") == "ip-1");
    CHECK(!tree.exact_lookup("www.example.com").has_value());

    tree.insert("www.example.com", "ip-2");
    tree.insert("api.example.com", "ip-3");
    CHECK_EQ(tree.size(), std::size_t{3});

    // Overwriting a record does not increase the entry count.
    tree.insert("www.example.com", "ip-2b");
    CHECK_EQ(tree.size(), std::size_t{3});
    CHECK(*tree.exact_lookup("www.example.com") == "ip-2b");
}

TEST_CASE(domain_tree_wildcard_resolution) {
    DomainTree<std::string> tree;
    tree.insert("example.com", "zone");
    tree.insert("www.example.com", "exact-www");
    tree.insert("*.example.com", "wild-example");
    tree.insert("*.cdn.example.com", "wild-cdn");

    CHECK(*tree.resolve("www.example.com") == "exact-www"); // exact wins over wildcard
    CHECK(*tree.resolve("blog.example.com") == "wild-example");
    CHECK(*tree.resolve("deep.blog.example.com") == "wild-example");
    CHECK(*tree.resolve("img.cdn.example.com") == "wild-cdn"); // closer wildcard wins
    CHECK(!tree.exact_lookup("blog.example.com").has_value());
    CHECK(*tree.resolve("example.com") == "zone");
    CHECK(!tree.resolve("example.org").has_value());

    tree.insert("*", "wild-root");
    CHECK(*tree.resolve("random.unknown") == "wild-root");
    CHECK(*tree.resolve("www.example.com") == "exact-www");
}

TEST_CASE(domain_tree_erase_and_clear) {
    DomainTree<std::string> tree;
    tree.insert("www.example.com", "ip-1");
    tree.insert("*.example.com", "wild");

    CHECK(tree.erase("www.example.com"));
    CHECK(!tree.erase("www.example.com"));
    CHECK_EQ(tree.size(), std::size_t{1});
    CHECK(!tree.exact_lookup("www.example.com").has_value());
    CHECK(*tree.resolve("www.example.com") == "wild");
    CHECK(tree.erase("*.example.com"));
    CHECK(tree.empty());
    CHECK(!tree.resolve("www.example.com").has_value());

    tree.insert("a.example.com", "a");
    tree.clear();
    CHECK(tree.empty());
    CHECK(!tree.exact_lookup("a.example.com").has_value());
}

TEST_CASE(domain_tree_rejects_invalid_names) {
    DomainTree<std::string> tree;
    CHECK(throws_invalid_argument([&] { tree.insert("", "x"); }));
    CHECK(throws_invalid_argument([&] { tree.insert("a..b", "x"); }));
    CHECK(throws_invalid_argument([&] { tree.insert(".example.com", "x"); }));
    CHECK(throws_invalid_argument([&] { tree.insert("example.com..", "x"); }));
    CHECK(throws_invalid_argument([&] { tree.insert("bad label.com", "x"); }));
    CHECK(throws_invalid_argument([&] { tree.insert("a.*.com", "x"); }));
    CHECK(throws_invalid_argument([&] { tree.insert("*a.com", "x"); }));
    CHECK(throws_invalid_argument([&] { tree.insert("a*.com", "x"); }));
    CHECK(throws_invalid_argument([&] { tree.insert(std::string(64, 'a') + ".com", "x"); }));
    CHECK(throws_invalid_argument([&] { (void)tree.exact_lookup("*.example.com"); }));
    CHECK(throws_invalid_argument([&] { (void)tree.resolve("*.example.com"); }));
    CHECK(tree.empty());

    // Wildcard is only allowed as the whole leftmost label on insert/erase.
    tree.insert("*.example.com", "wild");
    CHECK_EQ(tree.size(), std::size_t{1});
    CHECK(tree.erase("*.example.com"));
    CHECK(tree.empty());
}
