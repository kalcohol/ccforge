// A separate translation unit checks the copied header in isolation.
#ifdef CCFORGE_COPIED_RECIPE
#if __has_include(<forge/recipes/io/frame16.hpp>)
#error A forge::forge consumer must not inherit the recipes include root
#endif
#include "local_recipe.hpp"
#else
#include <forge/recipes/io/frame16.hpp>
#endif

#include <forge/io/memory_stream.hpp>
#include <string_view>

bool verify_binary_record() {
    forge::io::memory_read_stream wire{std::string_view{"\0\1X", 3}, 1};
    char data{};
    auto frame = forge::recipes::read_frame16(wire, {&data, 1});
    return frame && forge::io::get<2>(frame) == 1 && data == 'X';
}
