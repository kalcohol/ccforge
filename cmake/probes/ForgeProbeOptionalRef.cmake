# Reference specialization of std::optional (P2988). The older <optional>
# feature macro and the ability to name optional<int&> do not show that the
# specialization exists: the primary template rejects references on instantiation.
include("${CMAKE_CURRENT_LIST_DIR}/ForgeNativeChecks.cmake")

_forge_check_native_declaration("
    #include <version>
    #include <optional>
    #include <ranges>
    #if !defined(__cpp_lib_optional) || __cpp_lib_optional < 202506L
    #error incomplete optional reference surface
    #endif

    using O = std::optional<int&>;
    static_assert(std::ranges::contiguous_range<O>);
    static_assert(std::ranges::borrowed_range<O>);

    // LWG 4406: value_or implicitly converts its fallback.
    struct result {
        int n;
        constexpr explicit result(int) : n(1) {}
        constexpr result(long) : n(2) {}
    };
    static_assert(std::optional<result&>{}.value_or(0).n == 2);

    constexpr bool check_optional() {
        int first = 1;
        int second = 2;
        O ref(first);
        ref = O(second);
        std::optional<const int&> converted(ref);
        auto transformed = ref.transform([](int value) { return value + 1; });
        auto chained = ref.and_then([](int& value) { return O(value); });
        auto recovered = O{}.or_else([&] { return O(first); });
        ref.reset();
        ref.emplace(first);
        return &ref.value() == &first && &*converted == &second &&
            *transformed == 3 && &*chained == &second && &*recovered == &first;
    }
    static_assert(check_optional());
    int main() { return 0; }
" FORGE_OPTIONAL_REF_FULL)

_forge_check_native_declaration("
    #include <version>
    #if __has_include(<optional>)
    #include <optional>
    #endif
    #if !defined(__cpp_lib_optional) || __cpp_lib_optional < 202506L
    #error no optional reference feature macro
    #endif
    int main() { return 0; }
" FORGE_OPTIONAL_REF_PARTIAL_MACRO)

_forge_check_native_declaration("
    #include <optional>
    static_assert(sizeof(std::optional<int&>) > 0);
    int main() { return 0; }
" FORGE_OPTIONAL_REF_PARTIAL_TYPE)

set(FORGE_OPTIONAL_REF_PARTIAL FALSE)
if(FORGE_OPTIONAL_REF_PARTIAL_MACRO OR FORGE_OPTIONAL_REF_PARTIAL_TYPE)
    set(FORGE_OPTIONAL_REF_PARTIAL TRUE)
endif()

set(FORGE_HAS_OPTIONAL_REF_BACKPORT FALSE)
if(FORGE_OPTIONAL_REF_FULL OR FORGE_OPTIONAL_REF_PARTIAL)
    _forge_decide("std::optional<T&>" OPTIONAL_REF
        FORGE_OPTIONAL_REF_FULL FORGE_OPTIONAL_REF_PARTIAL NO_FORCE)
else()
    _forge_check_native_declaration("
        #include <optional>
        constexpr std::optional<int> value(7);
        static_assert(*value.transform([](int i) { return i + 1; }) == 8);
        int main() { return 0; }
    " FORGE_BASE_OPTIONAL_AVAILABLE)
    if(FORGE_BASE_OPTIONAL_AVAILABLE)
        set(FORGE_HAS_OPTIONAL_REF_BACKPORT TRUE)
        _forge_decide("std::optional<T&>" OPTIONAL_REF
            FORGE_OPTIONAL_REF_FULL FORGE_OPTIONAL_REF_PARTIAL NO_FORCE)
    else()
        target_compile_definitions(${FORGE_BACKPORT_TARGET} INTERFACE
            FORGE_NO_BASE_OPTIONAL=1)
        message(STATUS "CC Forge probe: OPTIONAL_REF=UNAVAILABLE")
        message(WARNING "CC Forge: the configured standard library has no usable base <optional>; the std::optional<T&> backport is unavailable")
    endif()
endif()
