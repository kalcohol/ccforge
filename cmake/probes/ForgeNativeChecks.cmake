# Native checks for the standard-header probes, by purpose. Both see native
# headers only: they run before the shadow include root is added.
#
# A declaration check compiles and does not link an executable, so that a
# declaration whose runtime only the final application supplies is still seen.
# A missed declaration would let Forge inject over a vendor's name. The check
# sees what a consumer's translation unit sees: the caller's libraries stay,
# because an imported target among them can carry include directories,
# definitions and compile options, and the thread library that forge::std
# gives every consumer is added for the same reason. A static library
# applies those usage requirements and links none of them. Link options are
# the one input CMake hands to the archiver, where an executable-only option
# is an error, so they do not reach this check.
function(_forge_check_native_declaration source result_var)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
    set(CMAKE_REQUIRED_LINK_OPTIONS "")
    if(TARGET Threads::Threads)
        list(APPEND CMAKE_REQUIRED_LIBRARIES Threads::Threads)
    endif()
    _forge_probe_compile("${source}" ${result_var})
endfunction()

# A program check answers whether a facility is usable. It links an
# executable whatever the toolchain file selected for try-compiles, with the
# caller's link inputs and the thread library that forge::std supplies to
# every consumer. Always retry the link. A compile-time rejection can
# still use a checked source-specific negative entry.
function(_forge_check_native_program source result_var)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE EXECUTABLE)
    if(TARGET Threads::Threads)
        list(APPEND CMAKE_REQUIRED_LIBRARIES Threads::Threads)
    endif()
    unset(${result_var} CACHE)
    _forge_probe_compile("${source}" ${result_var})
endfunction()

# Both as_input and cache_latest require the C++23 pipeable closure base.
function(_forge_check_ranges_closure)
    _forge_check_native_declaration("
        #include <ranges>
        struct closure : std::ranges::range_adaptor_closure<closure> {
            constexpr auto operator()(int (&a)[2]) const { return std::views::all(a); }
        };
        static_assert([] { int a[2]{}; return (a | closure{}).size() == 2; }());
    " FORGE_RANGES_CLOSURE)
endfunction()
