#include "test_framework.hpp"

#include "prefix/auth.hpp"
#include "prefix/crypto.hpp"

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

using namespace prefix;

TEST_CASE(sha256_matches_known_vectors) {
    CHECK(to_hex(sha256("")) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(to_hex(sha256("abc")) ==
          "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(to_hex(sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")) ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    // Longer than one 64-byte block, exercising multi-block padding.
    const std::string long_input(1000, 'a');
    CHECK(to_hex(sha256(long_input)) ==
          "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3");
}

TEST_CASE(hmac_sha256_matches_rfc4231_vectors) {
    std::vector<std::uint8_t> key1(20, 0x0b);
    const std::string data1 = "Hi There";
    CHECK(to_hex(hmac_sha256(key1.data(), key1.size(),
                             reinterpret_cast<const std::uint8_t*>(data1.data()), data1.size())) ==
          "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");
    CHECK(to_hex(hmac_sha256("Jefe", "what do ya want for nothing?")) ==
          "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
}

TEST_CASE(pbkdf2_hmac_sha256_matches_known_vectors) {
    CHECK(to_hex(pbkdf2_hmac_sha256("password", "salt", 1, 32)) ==
          "120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b");
    CHECK(to_hex(pbkdf2_hmac_sha256("password", "salt", 2, 32)) ==
          "ae4d0c95af6b46d32d0adff928f06dd02a303f8ef3c251dfd6e2d85a95474c43");
    CHECK(to_hex(pbkdf2_hmac_sha256("password", "salt", 4096, 32)) ==
          "c5e478d59288c841aa530db6845c4c8d962893a001ce4e11a4963873aa98134a");
    // Long salt / multi-block derived key sanity: 48 bytes = 32 + 16.
    const std::vector<std::uint8_t> dk = pbkdf2_hmac_sha256("password", "salt", 1, 48);
    CHECK_EQ(dk.size(), std::size_t{48});
    CHECK(to_hex(std::vector<std::uint8_t>(dk.begin(), dk.begin() + 32)) ==
          "120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b");
}

TEST_CASE(hex_and_constant_time_helpers) {
    const std::vector<std::uint8_t> bytes = {0x00, 0x0f, 0xa5, 0xff};
    CHECK(to_hex(bytes) == "000fa5ff");
    const auto decoded = from_hex("000FA5ff");
    CHECK(decoded.has_value());
    CHECK(*decoded == bytes);
    CHECK(!from_hex("0").has_value());
    CHECK(!from_hex("zz").has_value());
    CHECK(constant_time_equal("abc", "abc"));
    CHECK(!constant_time_equal("abc", "abd"));
    CHECK(!constant_time_equal("abc", "ab"));

    const std::string random_a = secure_random_hex(16);
    const std::string random_b = secure_random_hex(16);
    CHECK_EQ(random_a.size(), std::size_t{32});
    CHECK_EQ(random_b.size(), std::size_t{32});
    CHECK(random_a != random_b);
    CHECK(from_hex(random_a).has_value());
}

TEST_CASE(password_credentials_and_verification) {
    const UserCredential credential = create_credential("correct horse battery staple", 1000);
    CHECK_EQ(credential.iterations, std::uint32_t{1000});
    CHECK_EQ(credential.salt_hex.size(), std::size_t{32});
    CHECK_EQ(credential.hash_hex.size(), std::size_t{64});
    CHECK(verify_password(credential, "correct horse battery staple"));
    CHECK(!verify_password(credential, "wrong password"));
    CHECK(!verify_password(credential, ""));

    UserCredential malformed = credential;
    malformed.salt_hex = "zz";
    CHECK(!verify_password(malformed, "correct horse battery staple"));
    malformed = credential;
    malformed.iterations = 0;
    CHECK(!verify_password(malformed, "correct horse battery staple"));

    UserStore users;
    std::string error;
    CHECK(add_user(users, "alice", "wonderland", 2000, &error));
    CHECK(!add_user(users, "alice", "again", 2000, &error));
    CHECK(!add_user(users, "bad name", "x", 2000, &error));
    CHECK(!add_user(users, "bob", "", 2000, &error));
    CHECK(verify_password(users.at("alice"), "wonderland"));
    CHECK(!verify_password(users.at("alice"), "Wonderland"));
}

TEST_CASE(users_file_roundtrip_and_errors) {
    const std::string path = "test_users_tmp.txt";
    std::remove(path.c_str());
    UserStore users;
    std::string error;
    CHECK(add_user(users, "alice", "secret-a", 500, &error));
    CHECK(add_user(users, "bob", "secret-b", 500, &error));
    CHECK(save_users_file(path, users, &error));

    UserStore loaded;
    CHECK(load_users_file(path, loaded, &error));
    CHECK_EQ(loaded.size(), std::size_t{2});
    CHECK(loaded.find("alice") != loaded.end());
    CHECK(loaded.find("bob") != loaded.end());
    CHECK(verify_password(loaded.at("alice"), "secret-a"));
    CHECK(verify_password(loaded.at("bob"), "secret-b"));

    const std::string bad_path = "test_users_bad_tmp.txt";
    {
        std::ofstream bad(bad_path, std::ios::binary | std::ios::trunc);
        bad << "# comment\nnot-a-valid-line\n";
    }
    UserStore bad_users;
    CHECK(!load_users_file(bad_path, bad_users, &error));
    CHECK(error.find("line 2") != std::string::npos);

    const std::string missing_path = "definitely_missing_users_file.txt";
    CHECK(!load_users_file(missing_path, bad_users, &error));

    std::remove(path.c_str());
    std::remove(bad_path.c_str());
}
