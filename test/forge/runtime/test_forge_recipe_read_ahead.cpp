#include <forge/recipes/io/read_ahead.hpp>
#include <forge/io/memory_stream.hpp>
#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>

namespace {

namespace io = forge::io;
using forge::recipes::read_ahead;
using io::get;
using result = io::io_result<std::size_t>;
using reader = read_ahead<io::memory_read_stream>;

static_assert(io::read_stream<reader>);
static_assert(!std::is_copy_constructible_v<reader>);
static_assert(!std::is_move_constructible_v<reader>);

struct counting_stream {
    io::memory_read_stream input;
    std::size_t calls = 0;

    auto read_some(io::mutable_buffer&& output) -> result {
        ++calls;
        return input.read_some(output);
    }
};

TEST(ForgeRecipeReadAhead, ReusesShortReadsAcrossRecords) {
    for (std::size_t fragment : {1u, 3u, 64u}) {
        SCOPED_TRACE(fragment);
        counting_stream source{io::memory_read_stream{"A\n\nB\nend", fragment}};
        std::array<std::byte, 64> window;
        read_ahead input{source, io::mutable_buffer{window.data(), window.size()}};
        std::string line;
        for (auto expected : {"A\n", "\n", "B\n"}) {
            ASSERT_TRUE(io::read_until(input, line, '\n', 2));
            EXPECT_EQ(line, expected);
        }
        EXPECT_TRUE(io::read_until(input, line).eof());
        EXPECT_EQ(line, "end");
        EXPECT_EQ(source.calls, (8u + fragment - 1) / fragment + 1);
        EXPECT_EQ(input.buffered(), 0u);
    }
}

TEST(ForgeRecipeReadAhead, KeepsSuffixAfterLimitAndAcrossParserHandoff) {
    io::memory_read_stream source{"DATA\nbody"};
    char window[32];
    read_ahead input{source, io::mutable_buffer{window, sizeof window}};
    std::string line;
    EXPECT_EQ(io::read_until(input, line, '\n', 4).error(), std::errc::message_size);
    EXPECT_EQ(line, "DATA");
    EXPECT_EQ(input.buffered(), 5u);
    EXPECT_TRUE(source.eof());

    io::any_read_stream next{input};
    ASSERT_TRUE(io::read_until(next, line));
    EXPECT_EQ(line, "\n");
    char body[8];
    auto result = io::read_exactly(next, {body, sizeof body});
    EXPECT_TRUE(result.eof());
    ASSERT_EQ(get<1>(result), 4u);
    EXPECT_EQ(std::string_view(body, 4), "body");
}

TEST(ForgeRecipeReadAhead, ErrorAccompaniesTheLastByteEvenWhenItIsADelimiter) {
    using step = io::scripted_read_step;
    const auto error = std::make_error_code(std::errc::connection_reset);
    io::scripted_read_stream source{step::bytes_then_error("one\ntwo\n", error),
                                    step::bytes("next\n")};
    char window[16];
    read_ahead input{source, io::mutable_buffer{window, sizeof window}};
    std::string line;
    ASSERT_TRUE(io::read_until(input, line));
    EXPECT_EQ(line, "one\n");
    EXPECT_EQ(input.buffered(), 4u);
    EXPECT_TRUE(input.read_some({}));
    EXPECT_EQ(input.buffered(), 4u);
    EXPECT_EQ(io::read_until(input, line).error(), error);
    EXPECT_EQ(line, "two\n");
    ASSERT_TRUE(io::read_until(input, line));
    EXPECT_EQ(line, "next\n");
}

TEST(ForgeRecipeReadAhead, PreservesEofWithBytesAndDoesNotRetryEmptyProgress) {
    struct stream {
        int calls = 0;
        auto read_some(io::mutable_buffer output) -> result {
            ++calls;
            if (calls == 1) return result::success(0);
            return result::end_of_file(io::buffer_copy(output, io::const_buffer{"abc", 3}));
        }
    } source;
    char window[8];
    read_ahead input{source, io::mutable_buffer{window, sizeof window}};
    char data[2];
    auto none = input.read_some({data, 2});
    ASSERT_TRUE(none);
    EXPECT_EQ(get<1>(none), 0u);
    EXPECT_EQ(source.calls, 1);
    ASSERT_TRUE(input.read_some({data, 2}));
    EXPECT_EQ(std::string_view(data, 2), "ab");
    auto last = input.read_some({data, 2});
    ASSERT_TRUE(last.eof());
    EXPECT_EQ(get<1>(last), 1u);
    EXPECT_EQ(data[0], 'c');
    EXPECT_EQ(source.calls, 2);
}

TEST(ForgeRecipeReadAhead, EmptyDestinationDoesNothingAndLargeReadsBypassTheWindow) {
    for (std::size_t size : {0u, 2u, 4u}) {
        counting_stream source{io::memory_read_stream{"abcd"}};
        char window[4]{};
        read_ahead input{source, io::mutable_buffer{window, size}};
        EXPECT_TRUE(input.read_some({}));
        EXPECT_EQ(source.calls, 0u);
        char data[4];
        auto read = input.read_some({data, sizeof data});
        ASSERT_TRUE(read);
        EXPECT_EQ(get<1>(read), 4u);
        EXPECT_EQ(std::string_view(data, 4), "abcd");
        EXPECT_EQ(source.calls, 1u);
        EXPECT_EQ(input.buffered(), 0u);
        EXPECT_EQ(window[0], '\0');
    }
}

} // namespace
