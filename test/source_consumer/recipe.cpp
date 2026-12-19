// Build the same program both with forge::recipes and with one copied header.
#ifdef CCFORGE_COPIED_RECIPE
#if __has_include(<forge/recipes/io/line_protocol.hpp>)
#error A forge::forge consumer must not inherit the recipes include root
#endif
#include "local_line.hpp"
#else
#include <forge/recipes/io/line_protocol.hpp>
#endif

#include <forge/io/memory_stream.hpp>
#include <string_view>

bool verify_binary_record();

int main() {
    forge::io::memory_read_stream input{std::string_view{"HELLO\n"}, 2};
    auto result = forge::recipes::read_line(input, 6);
    return result && forge::io::get<1>(result) == "HELLO" && verify_binary_record() ? 0 : 1;
}
