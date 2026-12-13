# std::inplace_vector (P0843 and P3981). Old try_* result types count as
# partial support, as do a feature macro or a declaration by itself.
include("${CMAKE_CURRENT_LIST_DIR}/ForgeNativeChecks.cmake")

_forge_check_native_program("
    #include <version>
    #include <inplace_vector>
    #include <array>
    #include <concepts>
    #include <iterator>
    #include <optional>
    #if !defined(__cpp_lib_inplace_vector) || __cpp_lib_inplace_vector < 202603L
    #error incomplete inplace_vector surface
    #endif

    using V = std::inplace_vector<int, 8>;
    static_assert(std::contiguous_iterator<V::iterator>);
    static_assert(std::inplace_vector<int, 0>{}.capacity() == 0);
    static_assert(requires(V& v, const int& value) {
        { v.try_push_back(value) } -> std::same_as<std::optional<int&>>;
        { v.try_push_back(1) } -> std::same_as<std::optional<int&>>;
        { v.try_emplace_back(1) } -> std::same_as<std::optional<int&>>;
    });

    int main() {
        std::array<int, 2> values{1, 2};
        V a(std::from_range, values);
        a.assign_range(values);
        a.append_range(values);
        a.insert_range(a.begin(), values);
        a.unchecked_push_back(7);
        auto inserted = a.try_emplace_back(8);
        auto rejected = a.try_push_back(9);
        a.erase(a.begin());
        std::erase(a, 7);
        std::erase_if(a, [](int value) { return value == 8; });
        V b;
        b.unchecked_emplace_back(11);
        a.swap(b);
        return b.front() + inserted.has_value() + rejected.has_value();
    }
" FORGE_INPLACE_VECTOR_FULL)

_forge_check_native_declaration("
    #include <version>
    #if __has_include(<inplace_vector>)
    #include <inplace_vector>
    #endif
    #ifndef __cpp_lib_inplace_vector
    #error no inplace_vector feature macro
    #endif
    int main() { return 0; }
" FORGE_INPLACE_VECTOR_PARTIAL_MACRO)

_forge_check_native_declaration("
    #include <inplace_vector>
    using std::inplace_vector;
    int main() { return 0; }
" FORGE_INPLACE_VECTOR_PARTIAL_TEMPLATE)

set(FORGE_INPLACE_VECTOR_PARTIAL FALSE)
if(FORGE_INPLACE_VECTOR_PARTIAL_MACRO OR FORGE_INPLACE_VECTOR_PARTIAL_TEMPLATE)
    set(FORGE_INPLACE_VECTOR_PARTIAL TRUE)
endif()

set(FORGE_HAS_INPLACE_VECTOR_BACKPORT FALSE)
if(FORGE_INPLACE_VECTOR_FULL OR FORGE_INPLACE_VECTOR_PARTIAL)
    _forge_decide("std::inplace_vector" INPLACE_VECTOR
        FORGE_INPLACE_VECTOR_FULL FORGE_INPLACE_VECTOR_PARTIAL NO_FORCE)
else()
    _forge_check_native_declaration("
        #include <ranges>
        constexpr std::from_range_t tag = std::from_range;
        int main() { return 0; }
    " FORGE_INPLACE_VECTOR_FROM_RANGE)
    # A partial reference optional may still support the operations needed to
    # return an engaged or empty result from each try_* modifier.
    if(FORGE_OPTIONAL_REF_PARTIAL AND NOT FORGE_OPTIONAL_REF_FULL)
        _forge_check_native_declaration("
            #include <optional>
            constexpr bool check_optional() {
                int element = 1;
                std::optional<int&> success(std::in_place, element);
                std::optional<int&> failure = std::nullopt;
                return success && &*success == &element && !failure;
            }
            static_assert(check_optional());
            int main() { return 0; }
        " FORGE_INPLACE_VECTOR_NATIVE_OPTIONAL_READY)
    endif()

    if(FORGE_INPLACE_VECTOR_FROM_RANGE AND
            (FORGE_OPTIONAL_REF_FULL OR FORGE_HAS_OPTIONAL_REF_BACKPORT
             OR (FORGE_OPTIONAL_REF_PARTIAL AND FORGE_INPLACE_VECTOR_NATIVE_OPTIONAL_READY)))
        set(FORGE_HAS_INPLACE_VECTOR_BACKPORT TRUE)
        _forge_decide("std::inplace_vector" INPLACE_VECTOR
            FORGE_INPLACE_VECTOR_FULL FORGE_INPLACE_VECTOR_PARTIAL NO_FORCE)
    else()
        target_compile_definitions(${FORGE_BACKPORT_TARGET} INTERFACE
            FORGE_NO_INPLACE_VECTOR_BACKPORT=1)
        message(STATUS "CC Forge probe: INPLACE_VECTOR=UNAVAILABLE")
        message(WARNING "CC Forge: the std::inplace_vector backport requires std::from_range and a usable std::optional<T&> and is unavailable on this toolchain")
    endif()
endif()
