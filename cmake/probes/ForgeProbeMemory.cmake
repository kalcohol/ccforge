# P3019. Probe these names independently, even though they share <memory>.
include("${CMAKE_CURRENT_LIST_DIR}/ForgeNativeChecks.cmake")

_forge_check_native_program("
    #include <memory>
    #include <memory_resource>
    #include <concepts>
    #include <functional>
    #include <utility>
    #if !defined(__cpp_lib_indirect) || __cpp_lib_indirect < 202502L
    #error incomplete indirect surface
    #endif
    using V = std::indirect<int>;
    static_assert(std::same_as<std::pmr::indirect<int>,
        std::indirect<int, std::pmr::polymorphic_allocator<int>>>);
    static_assert(std::same_as<decltype(*std::declval<const V&&>()), const int&&>);
    int main() {
        V a(std::in_place, 1);
        V b(std::allocator_arg, a.get_allocator(), a);
        a = 2;
        b = std::move(a);
        swap(a, b);
        (void)std::hash<V>{}(a);
        return a.valueless_after_move() || a != 2 || (a <=> 2) != 0;
    }
" FORGE_INDIRECT_SURFACE)

# Check the moved-from postconditions without running a target executable.
# Several early implementations expose the final API before meeting them.
set(FORGE_INDIRECT_FULL FALSE)
if(FORGE_INDIRECT_SURFACE)
    _forge_check_native_declaration("
        #include <memory>
        #include <utility>
        template<class T> struct A {
            using value_type = T;
            int id;
            constexpr explicit A(int i) : id(i) {}
            template<class U> constexpr A(const A<U>& a) : id(a.id) {}
            constexpr T* allocate(std::size_t n) { return std::allocator<T>{}.allocate(n); }
            constexpr void deallocate(T* p, std::size_t n) {
                std::allocator<T>{}.deallocate(p, n);
            }
            constexpr bool operator==(const A&) const = default;
        };
        constexpr bool check_move() {
            using I = std::indirect<int, A<int>>;
            I x(std::allocator_arg, A<int>(1), 42);
            I y(std::allocator_arg, A<int>(2), std::move(x));
            I z(std::allocator_arg, A<int>(1), 0);
            z = std::move(y);
            return x.valueless_after_move() && y.valueless_after_move() && *z == 42;
        }
        static_assert(check_move());
        int main() { return 0; }
    " FORGE_INDIRECT_MOVE)
    set(FORGE_INDIRECT_FULL "${FORGE_INDIRECT_MOVE}")
endif()

_forge_check_native_program("
    #include <memory>
    #include <memory_resource>
    #include <concepts>
    #include <utility>
    #if !defined(__cpp_lib_polymorphic) || __cpp_lib_polymorphic < 202502L
    #error incomplete polymorphic surface
    #endif
    struct Base { virtual int get() const = 0; };
    struct Derived : Base { int get() const override { return 1; } };
    using V = std::polymorphic<Base>;
    static_assert(std::same_as<std::pmr::polymorphic<Base>,
        std::polymorphic<Base, std::pmr::polymorphic_allocator<Base>>>);
    static_assert(std::same_as<decltype(*std::declval<const V&>()), const Base&>);
    int main() {
        V a(std::in_place_type<Derived>);
        V b(std::allocator_arg, a.get_allocator(), a);
        V c(Derived{});
        c = a;
        b = std::move(c);
        swap(a, b);
        return a.valueless_after_move() || a->get() != 1;
    }
" FORGE_POLYMORPHIC_FULL)

foreach(_value_type IN ITEMS indirect polymorphic)
    string(TOUPPER "${_value_type}" _key)
    # Check the public names separately, including forward declarations
    # without default arguments, aliases alone and an early feature macro.
    _forge_check_native_declaration("
        #include <version>
        #include <memory>
        #ifndef __cpp_lib_${_value_type}
        #error no feature macro
        #endif
        int main() { return 0; }
    " FORGE_${_key}_PARTIAL_MACRO)
    _forge_check_native_declaration("
        #include <memory>
        using std::${_value_type};
        int main() { return 0; }
    " FORGE_${_key}_PARTIAL_TEMPLATE)
    _forge_check_native_declaration("
        #include <memory>
        #include <memory_resource>
        using std::pmr::${_value_type};
        int main() { return 0; }
    " FORGE_${_key}_PARTIAL_PMR)
    set(FORGE_${_key}_PARTIAL FALSE)
    if(FORGE_${_key}_PARTIAL_MACRO OR FORGE_${_key}_PARTIAL_TEMPLATE
            OR FORGE_${_key}_PARTIAL_PMR)
        set(FORGE_${_key}_PARTIAL TRUE)
    endif()
    _forge_decide("std::${_value_type}" ${_key}
        FORGE_${_key}_FULL FORGE_${_key}_PARTIAL NO_FORCE)
endforeach()
unset(_value_type)
unset(_key)
