#include "test_framework.hpp"

#include "prefix/net_protocol.hpp"

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

using namespace prefix::net;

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

template <class Function>
bool throws_logic_error(Function&& function) {
    try {
        function();
    } catch (const std::logic_error&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

} // namespace

TEST_CASE(message_escape_and_unescape_roundtrip) {
    const std::string raw = "line1\nline2\r\nback\\slash";
    CHECK(escape_value(raw) == "line1\\nline2\\r\\nback\\\\slash");
    const auto decoded = unescape_value(escape_value(raw));
    CHECK(decoded.has_value());
    CHECK(*decoded == raw);
    CHECK(!unescape_value("dangling\\").has_value());
    CHECK(!unescape_value("bad\\xescape").has_value());
}

TEST_CASE(message_encode_and_decode_roundtrip) {
    Message message;
    message.type = "ROUND";
    message.fields["round"] = "2";
    message.fields["level_name"] = "vlsm-101";
    message.fields["level"] = "name vlsm-101\nbase 192.168.0.0/22\n# \\ comment\n";

    const std::string payload = encode_message(message);
    const auto decoded = decode_message(payload);
    CHECK(decoded.has_value());
    CHECK(decoded->type == "ROUND");
    CHECK(decoded->get("round") == "2");
    CHECK(decoded->get("level_name") == "vlsm-101");
    CHECK(decoded->get("level") == message.fields.at("level"));
    CHECK(decoded->has("level"));
    CHECK(!decoded->has("missing"));
    CHECK(decoded->get("missing", "fallback") == "fallback");
}

TEST_CASE(message_decode_and_encode_reject_bad_payloads) {
    CHECK(!decode_message("").has_value());
    CHECK(!decode_message("\n").has_value());
    CHECK(!decode_message("TYPE\nno_equals_sign\n").has_value());
    CHECK(!decode_message("TYPE\n=value\n").has_value());
    CHECK(!decode_message("TYPE\nkey=bad\\x\n").has_value());
    CHECK(!decode_message("BAD=TYPE\nkey=value\n").has_value());

    Message no_type;
    CHECK(throws_invalid_argument([&] { (void)encode_message(no_type); }));
    Message bad_type;
    bad_type.type = "BAD TYPE\n";
    CHECK(throws_invalid_argument([&] { (void)encode_message(bad_type); }));
    Message bad_key;
    bad_key.type = "OK";
    bad_key.fields["a=b"] = "v";
    CHECK(throws_invalid_argument([&] { (void)encode_message(bad_key); }));
}

TEST_CASE(frame_encode_uses_big_endian_length_prefix) {
    const std::vector<std::uint8_t> frame = encode_frame("hello");
    CHECK_EQ(frame.size(), std::size_t{9});
    CHECK_EQ(frame[0], std::uint8_t{0});
    CHECK_EQ(frame[1], std::uint8_t{0});
    CHECK_EQ(frame[2], std::uint8_t{0});
    CHECK_EQ(frame[3], std::uint8_t{5});
    CHECK(frame[4] == static_cast<std::uint8_t>('h'));

    CHECK(throws_invalid_argument([] { (void)encode_frame(""); }));
    const std::string too_big(kMaxFrameSize + 1, 'x');
    CHECK(throws_invalid_argument([&] { (void)encode_frame(too_big); }));
}

TEST_CASE(frame_decoder_handles_sticky_and_split_tcp_chunks) {
    // Three "sticky" frames delivered in one stream and also byte by byte.
    const std::vector<std::uint8_t> frame1 = encode_frame("one");
    const std::vector<std::uint8_t> frame2 = encode_frame(encode_message(Message{"HELLO", {{"name", "alice"}}}));
    const std::vector<std::uint8_t> frame3 = encode_frame("three\nwith\nnewlines");

    std::vector<std::uint8_t> stream;
    stream.insert(stream.end(), frame1.begin(), frame1.end());
    stream.insert(stream.end(), frame2.begin(), frame2.end());
    stream.insert(stream.end(), frame3.begin(), frame3.end());

    FrameDecoder sticky;
    CHECK(sticky.feed(stream.data(), stream.size()));
    CHECK(sticky.has_frame());
    CHECK(sticky.pop_frame() == "one");
    CHECK(sticky.has_frame());
    const std::string second = sticky.pop_frame();
    const auto decoded = decode_message(second);
    CHECK(decoded.has_value());
    CHECK(decoded->type == "HELLO");
    CHECK(decoded->get("name") == "alice");
    CHECK(sticky.has_frame());
    CHECK(sticky.pop_frame() == "three\nwith\nnewlines");
    CHECK(!sticky.has_frame());
    CHECK_EQ(sticky.buffered_bytes(), std::size_t{0});
    CHECK(!sticky.failed());

    FrameDecoder byte_by_byte;
    std::vector<std::string> frames;
    for (const std::uint8_t byte : stream) {
        CHECK(byte_by_byte.feed(&byte, 1));
        while (byte_by_byte.has_frame()) {
            frames.push_back(byte_by_byte.pop_frame());
        }
    }
    CHECK_EQ(frames.size(), std::size_t{3});
    CHECK(frames[0] == "one");
    CHECK(frames[2] == "three\nwith\nnewlines");
    CHECK(throws_logic_error([&] { (void)byte_by_byte.pop_frame(); }));
}

TEST_CASE(frame_decoder_rejects_zero_and_oversized_lengths) {
    const std::vector<std::uint8_t> zero_length = {0, 0, 0, 0};
    FrameDecoder zero;
    CHECK(!zero.feed(zero_length.data(), zero_length.size()));
    CHECK(zero.failed());
    CHECK(!zero.feed("x"));

    // 0x00200000 = 2 MiB > kMaxFrameSize
    const std::vector<std::uint8_t> too_big = {0x00, 0x20, 0x00, 0x00};
    FrameDecoder oversized;
    CHECK(!oversized.feed(too_big.data(), too_big.size()));
    CHECK(oversized.failed());
    CHECK(!oversized.has_frame());

    FrameDecoder reset;
    CHECK(!reset.feed(zero_length.data(), zero_length.size()));
    reset.clear();
    CHECK(!reset.failed());
    const std::vector<std::uint8_t> ok = encode_frame("ok");
    CHECK(reset.feed(ok.data(), ok.size()));
    CHECK(reset.has_frame());
    CHECK(reset.pop_frame() == "ok");
}
