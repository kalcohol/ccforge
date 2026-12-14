#include <forge/recipes/io/line_protocol.hpp>
#include <forge/io/memory_stream.hpp>
#include <gtest/gtest.h>

#include <system_error>

namespace {

using forge::io::get;
using forge::io::scripted_read_step;
using forge::recipes::read_line;
using forge::recipes::write_line;

TEST(ForgeRecipeLineProtocol, ConsumesExactlyOneRecordIncludingEmptyLines) {
    forge::io::scripted_read_stream source{
        scripted_read_step::bytes("PI"), scripted_read_step::bytes("NG\n\nend")};
    forge::io::any_read_stream input{source};
    auto first = read_line(input, 5);
    ASSERT_TRUE(first);
    EXPECT_EQ(get<1>(first), "PING");
    auto empty = read_line(input, 1);
    ASSERT_TRUE(empty);
    EXPECT_EQ(get<1>(empty), "");
    auto incomplete = read_line(input, 5);
    EXPECT_TRUE(incomplete.eof());
    EXPECT_EQ(get<1>(incomplete), "end");
    EXPECT_TRUE(read_line(input, 5).eof());
}

TEST(ForgeRecipeLineProtocol, ReportsOversizeAndLeavesRemainderForCaller) {
    forge::io::memory_read_stream input{"PING\n"};
    auto result = read_line(input, 4);
    EXPECT_EQ(result.error(), std::errc::message_size);
    EXPECT_EQ(get<1>(result), "PING");
    EXPECT_EQ(input.remaining(), 1u);
}

TEST(ForgeRecipeLineProtocol, ErrorWinsEvenWithFinalDelimiter) {
    auto error = std::make_error_code(std::errc::io_error);
    forge::io::scripted_read_stream input{
        scripted_read_step::bytes_then_error("OK\n", error)};
    auto result = read_line(input, 3);
    EXPECT_EQ(result.error(), error);
    EXPECT_EQ(get<1>(result), "OK\n");
}

TEST(ForgeRecipeLineProtocol, RejectsEmbeddedDelimiterAndRoundTripsPayload) {
    forge::io::memory_write_stream output;
    auto invalid = write_line(output, "two\nlines");
    EXPECT_EQ(invalid.error(), std::errc::invalid_argument);
    EXPECT_EQ(get<1>(invalid), 0u);
    EXPECT_EQ(output.size(), 0u);

    auto success = write_line(output, "OK");
    ASSERT_TRUE(success);
    EXPECT_EQ(get<1>(success), 3u);
    forge::io::memory_read_stream input{forge::io::const_buffer{output.bytes()}};
    auto line = read_line(input, 3);
    ASSERT_TRUE(line);
    EXPECT_EQ(get<1>(line), "OK");
}

TEST(ForgeRecipeLineProtocol, ReportsProgressWhenOnlyDelimiterDoesNotFit) {
    forge::io::memory_write_stream output{2};
    auto result = write_line(output, "OK");
    EXPECT_EQ(result.error(), std::errc::io_error);
    EXPECT_EQ(get<1>(result), 2u);
}

} // namespace
