#ifdef CCFORGE_COPIED_RECIPE
#if __has_include(<forge/recipes/io/read_ahead.hpp>)
#error A forge::forge consumer must not inherit the recipes include root
#endif
#include "local_recipe.hpp"
#else
#include <forge/recipes/io/read_ahead.hpp>
#endif

#include <forge/io/memory_stream.hpp>
#include <string_view>

bool verify_read_ahead() {
    forge::io::memory_read_stream input{std::string_view{"AB"}};
    char window[2]{};
    forge::recipes::read_ahead reader{input, {window, sizeof(window)}};
    char byte{};
    if (!reader.read_some({&byte, 1}) || byte != 'A') return false;
    if (!input.eof() || reader.buffered() != 1) return false;
    return reader.read_some({&byte, 1}) && byte == 'B' && reader.buffered() == 0;
}
