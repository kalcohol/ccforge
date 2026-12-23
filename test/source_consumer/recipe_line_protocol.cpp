// Build the same program both with forge::recipes and with one copied header.
#ifdef CCFORGE_COPIED_RECIPE
#if __has_include(<forge/recipes/io/line_protocol.hpp>)
#error A forge::forge consumer must not inherit the recipes include root
#endif
#include "local_recipe.hpp"
#else
#include <forge/recipes/io/line_protocol.hpp>
#endif

#include <forge/io/memory_stream.hpp>
#include <string_view>

bool verify_binary_record();
bool verify_read_ahead();
bool verify_async_drain();
bool verify_bounded_pipeline();
bool verify_bounded_unordered();

int main() {
    forge::io::memory_read_stream input{std::string_view{"HELLO\n"}, 2};
    auto result = forge::recipes::read_line(input, 6);
    if (!result || forge::io::get<1>(result) != "HELLO") return 1;
    if (!verify_binary_record() || !verify_read_ahead()) return 1;
    // A partial native sender implementation still supports the IO recipes.
#if !defined(FORGE_HAS_NATIVE_SENDERS) || FORGE_NATIVE_SENDERS_COMPLETE
    if (!verify_async_drain() || !verify_bounded_pipeline() || !verify_bounded_unordered()) return 1;
#endif
    return 0;
}
