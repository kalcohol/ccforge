#include <forge/recipes/io/frame16.hpp>
#include <forge/io/memory_stream.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <string_view>
#include <system_error>
#include <vector>

namespace {
namespace io = forge::io;
using forge::recipes::read_frame16;
using forge::recipes::write_frame16;
using io::get;

TEST(ForgeRecipeFrame16, DecodesOneRecordAcrossEverySplit) {
    const std::string_view wire{"\0\3A\0B\0\0", 7};
    for (std::size_t split = 1; split < wire.size(); ++split) {
        SCOPED_TRACE(split);
        io::scripted_read_stream stream{
            io::scripted_read_step::bytes(wire.substr(0, split)),
            io::scripted_read_step::bytes(wire.substr(split))};
        io::any_read_stream input{stream};
        std::array<char, 4> payload{'?', '?', '?', '!'};
        auto body = read_frame16(input, {payload.data(), payload.size()});
        ASSERT_TRUE(body);
        EXPECT_EQ(get<1>(body), 2u);
        EXPECT_EQ(get<2>(body), 3u);
        EXPECT_EQ(std::string_view(payload.data(), 4), std::string_view("A\0B!", 4));
        auto empty = read_frame16(input, {});
        ASSERT_TRUE(empty);
        EXPECT_EQ(get<1>(empty), 2u);
        EXPECT_EQ(get<2>(empty), 0u);
        EXPECT_TRUE(read_frame16(input, {}).eof());
    }
}

TEST(ForgeRecipeFrame16, SeparatesCleanEndFromTruncatedPrefixAndBody) {
    const std::string_view wire{"\0\3ABC", 5};
    for (std::size_t n = 0; n < wire.size(); ++n) {
        io::memory_read_stream input{wire.substr(0, n), 1};
        std::array<char, 3> payload{};
        auto r = read_frame16(input, {payload.data(), payload.size()});
        EXPECT_TRUE(r.eof());
        EXPECT_EQ(get<1>(r), std::min(n, std::size_t{2}));
        EXPECT_EQ(get<2>(r), n - get<1>(r));
        EXPECT_EQ(std::string_view(payload.data(), get<2>(r)), wire.substr(2, get<2>(r)));
    }
}

TEST(ForgeRecipeFrame16, ReadErrorWinsEvenWithLastByte) {
    const std::string_view wire{"\0\3ABC", 5};
    const auto error = std::make_error_code(std::errc::io_error);
    for (std::size_t n = 1; n <= wire.size(); ++n) {
        io::scripted_read_stream input{
            io::scripted_read_step::bytes_then_error(wire.substr(0, n), error)};
        std::array<char, 3> payload{};
        auto r = read_frame16(input, {payload.data(), payload.size()});
        EXPECT_EQ(r.error(), error);
        EXPECT_EQ(get<1>(r), std::min(n, std::size_t{2}));
        EXPECT_EQ(get<2>(r), n - get<1>(r));
    }
}

TEST(ForgeRecipeFrame16, LimitsAreCheckedBeforeTransferringPayload) {
    io::memory_read_stream input{std::string_view{"\0\2ab", 4}};
    char dest = 'x';
    auto r = read_frame16(input, {&dest, 1});
    EXPECT_EQ(r.error(), std::errc::message_size);
    EXPECT_EQ(get<1>(r), 2u);
    EXPECT_EQ(get<2>(r), 0u);
    EXPECT_EQ(input.remaining(), 2u);
    EXPECT_EQ(dest, 'x');

    io::memory_write_stream output;
    std::vector<std::byte> data(65536);
    auto w = write_frame16(output, {data.data(), data.size()});
    EXPECT_EQ(w.error(), std::errc::message_size);
    EXPECT_EQ(get<1>(w), 0u);
    EXPECT_EQ(get<2>(w), 0u);
    EXPECT_EQ(output.size(), 0u);
}

TEST(ForgeRecipeFrame16, BigEndianLengthRoundTripsIncludingMaximum) {
    for (auto n : {0u, 1u, 255u, 256u, 513u, 65535u}) {
        std::vector<std::byte> source(n, std::byte{0xa5});
        io::memory_write_stream out;
        auto w = write_frame16(out, {source.data(), source.size()});
        ASSERT_TRUE(w);
        EXPECT_EQ(get<1>(w), 2u);
        EXPECT_EQ(get<2>(w), n);
        ASSERT_EQ(out.size(), n + 2);
        EXPECT_EQ(std::to_integer<unsigned>(out.bytes()[0]), n >> 8);
        EXPECT_EQ(std::to_integer<unsigned>(out.bytes()[1]), n & 255u);

        io::memory_read_stream input{io::const_buffer{out.bytes()}, 47};
        std::vector<std::byte> payload(n);
        auto r = read_frame16(input, {payload.data(), payload.size()});
        ASSERT_TRUE(r);
        EXPECT_EQ(get<2>(r), n);
        EXPECT_EQ(payload, source);
    }
}

TEST(ForgeRecipeFrame16, WritesThePrefixAndPayloadAcrossShortTransfers) {
    struct writer {
        io::memory_write_stream sink;

        auto write_some(io::const_buffer data) -> io::io_result<std::size_t> {
            return sink.write_some(io::buffer_prefix(1, data));
        }
    } output;
    auto w = write_frame16(output, {"A\0B", 3});
    ASSERT_TRUE(w);
    EXPECT_EQ(get<1>(w), 2u);
    EXPECT_EQ(get<2>(w), 3u);
    auto data = output.sink.bytes();
    EXPECT_EQ(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()),
              std::string_view("\0\3A\0B", 5));
}

TEST(ForgeRecipeFrame16, ReportsExactProgressOnShortWrites) {
    for (std::size_t n = 0; n < 5; ++n) {
        io::memory_write_stream output{n};
        auto w = write_frame16(output, {"abc", 3});
        EXPECT_EQ(w.error(), std::errc::io_error);
        EXPECT_EQ(get<1>(w), std::min(n, std::size_t{2}));
        EXPECT_EQ(get<2>(w), n - get<1>(w));
        EXPECT_EQ(output.size(), n);
    }
}
} // namespace
