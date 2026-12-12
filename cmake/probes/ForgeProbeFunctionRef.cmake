# [func.wrap.ref]. A native 202603L surface can run the common tests but
# predates assignment from compatible specializations (202604L).
include("${CMAKE_CURRENT_LIST_DIR}/ForgeNativeChecks.cmake")

_forge_check_native_declaration("
    #include <version>
    #include <functional>
    #ifndef __cpp_lib_function_ref
    using std::function_ref;
    #endif
    int main() { return 0; }
" FORGE_FUNCTION_REF_PARTIAL)

set(FORGE_HAS_FUNCTION_REF_BACKPORT FALSE)
set(FORGE_FUNCTION_REF_FULL FALSE)
if(FORGE_FUNCTION_REF_PARTIAL)
    _forge_check_native_program("
        #include <functional>
        #include <utility>
        #include <type_traits>
        #if !defined(__cpp_lib_function_ref) || __cpp_lib_function_ref < 202603L
        #error incomplete function_ref
        #endif
        struct value {
            int n;
            int read() const & noexcept { return n; }
        };
        int twice(int n) noexcept { return n + n; }
        int main() {
            value v{2};
            std::function_ref f(&twice);
            static_assert(std::is_same_v<decltype(f), std::function_ref<int(int) noexcept>>);
            static_assert(std::is_trivially_copyable_v<decltype(f)>);
            std::function_ref g(std::cw<&value::read>, v);
            std::function_ref h(std::cw<&value::n>, &v);
            std::function_ref<int() const noexcept> k(std::cw<&value::read>, &v);
            auto lambda = [&] { return v.n; };
            std::function_ref<int()> l(lambda);
            f = std::cw<&twice>;
            return f(g()) + h() + k() + l();
        }
    " FORGE_FUNCTION_REF_COMMON)
    if(FORGE_FUNCTION_REF_COMMON)
        _forge_check_native_declaration("
            #include <functional>
            #include <type_traits>
            #if __cpp_lib_function_ref < 202604L
            #error missing compatible assignment
            #endif
            using ref = std::function_ref<int()>;
            static_assert(std::is_assignable_v<ref&, std::function_ref<int() const noexcept>>);
            static_assert(!std::is_assignable_v<ref&, std::function_ref<short()>>);
            int main() { return 0; }
        " FORGE_FUNCTION_REF_ASSIGNMENT)
        set(FORGE_FUNCTION_REF_FULL ${FORGE_FUNCTION_REF_ASSIGNMENT})
    endif()
    _forge_decide("std::function_ref" FUNCTION_REF
        FORGE_FUNCTION_REF_FULL FORGE_FUNCTION_REF_PARTIAL NO_FORCE)
else()
    _forge_check_native_declaration("
        #include <functional>
        #include <memory>
        #include <utility>
        #if !defined(__cpp_lib_invoke_r) || __cpp_lib_invoke_r < 202106L
        #error missing invoke_r
        #endif
        int main() {
            auto f = [] { return 1; };
            return std::invoke_r<int>(*std::addressof(f));
        }
    " FORGE_FUNCTION_REF_INVOKE_R)
    if(FORGE_FUNCTION_REF_INVOKE_R AND (FORGE_CONSTANT_WRAPPER_FULL OR
            NOT FORGE_CONSTANT_WRAPPER_PARTIAL OR FORGE_FORCE_CONSTANT_WRAPPER_BACKPORT))
        set(FORGE_HAS_FUNCTION_REF_BACKPORT TRUE)
        _forge_decide("std::function_ref" FUNCTION_REF
            FORGE_FUNCTION_REF_FULL FORGE_FUNCTION_REF_PARTIAL NO_FORCE)
    else()
        target_compile_definitions(${FORGE_BACKPORT_TARGET} INTERFACE
            FORGE_NO_FUNCTION_REF_BACKPORT=1)
        message(STATUS "CC Forge probe: FUNCTION_REF=UNAVAILABLE")
        message(WARNING "CC Forge: the std::function_ref backport requires std::invoke_r and a current std::constant_wrapper")
    endif()
endif()
