# Most toolchains only have execution policies. Prove that every marker is
# absent with one successful compile. Any name collision, feature macro or
# inconclusive check falls through to the individual declaration probes.
# Check for the whole replacement namespace to cover all its nested names.
function(_forge_check_execution_absence)
    set(_forge_execution_markers
        just set_value_t set_error_t set_stopped_t connect_t start_t get_env get_env_t
        get_await_completion_adaptor_t as_awaitable as_awaitable_t schedule_from schedule_from_t
        transform_sender apply_sender sender_tag scheduler_tag receiver_tag operation_state_tag
        get_completion_signatures dependent_sender dependent_sender_error
        task task_scheduler with_error parallel_scheduler get_parallel_scheduler
        parallel_scheduler_replacement)
    set(_guards "")
    set(_fallbacks "")
    set(_checks "")
    foreach(_name IN LISTS _forge_execution_markers)
        string(APPEND _fallbacks "using ${_name} = forge_markers::missing;\n")
        string(APPEND _checks "static_assert(forge_markers::absent<${_name}>);\n")
    endforeach()
    foreach(_name IN LISTS _forge_execution_markers ITEMS get_scheduler_allocator get_scheduler_allocator_t)
        string(APPEND _guards "#ifdef ${_name}\n#error macro interferes with lookup\n#endif\n")
    endforeach()
    # Recheck even when a toolchain cannot scan header dependencies.
    unset(FORGE_EXECUTION_MARKERS_ABSENT CACHE)
    _forge_check_native_declaration("
        #include <execution>
        #if defined(__cpp_lib_senders)
        #error sender feature macro
        #endif
        ${_guards}
        // Keep fallbacks and std at the same namespace depth. Nesting a
        // fallback inside a check would hide declarations from the vendor.
        namespace forge_markers {
            struct missing;
            template<class> constexpr bool absent = false;
            template<> constexpr bool absent<missing> = true;
        }
        namespace forge_std_fallback {
            using get_scheduler_allocator = forge_markers::missing;
            using get_scheduler_allocator_t = forge_markers::missing;
        }
        namespace forge_std_check {
            using namespace std;
            using namespace forge_std_fallback;
            static_assert(forge_markers::absent<get_scheduler_allocator>);
            static_assert(forge_markers::absent<get_scheduler_allocator_t>);
        }
        namespace forge_execution_fallback {
            ${_fallbacks}
        }
        namespace forge_execution_check {
            using namespace std::execution;
            using namespace forge_execution_fallback;
            ${_checks}
        }
        #if defined(__has_include)
        #if __has_include(<version>)
        #include <version>
        #endif
        #endif
        #if defined(__cpp_lib_task) || defined(__cpp_lib_parallel_scheduler)
        #error task or parallel scheduler feature macro
        #endif
        int main() { return 0; }
    " FORGE_EXECUTION_MARKERS_ABSENT)
endfunction()

if(NOT FORGE_SENDERS_FULL)
    _forge_check_execution_absence()
    if(FORGE_EXECUTION_MARKERS_ABSENT)
        # A reconfigure may have removed a previously visible vendor header.
        foreach(_forge_marker IN LISTS _forge_execution_marker_results)
            unset(${_forge_marker} CACHE)
        endforeach()
        unset(_forge_marker)
        set(FORGE_SENDERS_PARTIAL FALSE)
        set(FORGE_TASK_PARTIAL FALSE)
        set(FORGE_PARALLEL_SCHEDULER_PARTIAL FALSE)
        set(FORGE_PARALLEL_SPI_PARTIAL FALSE)
        return()
    endif()
endif()

_forge_check_native_declaration("
    #include <execution>
    #if !defined(__cpp_lib_senders)
    #error no senders feature macro
    #endif
    int main() { return 0; }
" FORGE_SENDERS_PARTIAL_MACRO)
_forge_check_native_declaration("
    #include <execution>
    int main() {
        auto s = std::execution::just(1);
        (void)s;
        return 0;
    }
" FORGE_SENDERS_PARTIAL_FACTORY)

# A type marker can be a forward declaration. For the three CPO markers
# below, also check that the corresponding object has the expected type.
function(_forge_probe_sender_type key type)
    _forge_check_native_declaration("
    #include <execution>
    using probe = std::execution::${type};
    int main() {
        probe* p = nullptr;
        (void)p;
        return 0;
    }
" FORGE_SENDERS_PARTIAL_${key})
endfunction()

function(_forge_probe_sender_cpo key name)
    _forge_check_native_declaration("
    #include <execution>
    using probe = std::execution::${name}_t;
    int main() {
        const probe* p = &std::execution::${name};
        (void)p;
        return 0;
    }
" FORGE_SENDERS_PARTIAL_${key})
endfunction()

_forge_probe_sender_type(SET_VALUE set_value_t)
_forge_probe_sender_type(SET_ERROR set_error_t)
_forge_probe_sender_type(SET_STOPPED set_stopped_t)
_forge_probe_sender_type(CONNECT connect_t)
_forge_probe_sender_type(START start_t)
_forge_probe_sender_cpo(GET_ENV get_env)
# Either public name alone conflicts with the backport.
_forge_check_native_declaration("
    #include <execution>
    using probe = decltype(std::get_scheduler_allocator);
    int main() { return 0; }
" FORGE_SENDERS_PARTIAL_GET_SCHEDULER_ALLOCATOR)
_forge_check_native_declaration("
    #include <execution>
    using probe = std::get_scheduler_allocator_t;
    int main() { return 0; }
" FORGE_SENDERS_PARTIAL_GET_SCHEDULER_ALLOCATOR_TYPE)
_forge_probe_sender_type(AWAIT_ADAPTOR get_await_completion_adaptor_t)
_forge_probe_sender_cpo(AS_AWAITABLE as_awaitable)
_forge_probe_sender_cpo(SCHEDULE_FROM schedule_from)
_forge_check_native_declaration("
    #include <execution>
    int main() {
        auto sender = std::execution::just(1);
        auto&& transformed = std::execution::transform_sender(
            sender, std::execution::env<>{});
        (void)transformed;
        return 0;
    }
" FORGE_SENDERS_PARTIAL_TRANSFORM_SENDER)
_forge_check_native_declaration("
    #include <execution>
    struct probe_tag {};
    struct probe_domain {
        template<class Sender>
        int apply_sender(probe_tag, Sender&&) const noexcept { return 0; }
    };
    int main() {
        auto sender = std::execution::just(1);
        return std::execution::apply_sender(
            probe_domain{}, probe_tag{}, sender);
    }
" FORGE_SENDERS_PARTIAL_APPLY_SENDER)
_forge_probe_sender_type(SENDER_MARKER sender_tag)
_forge_probe_sender_type(SCHEDULER_MARKER scheduler_tag)
_forge_probe_sender_type(RECEIVER_MARKER receiver_tag)
_forge_probe_sender_type(OPERATION_MARKER operation_state_tag)
set(FORGE_SENDERS_PARTIAL FALSE)
foreach(_forge_marker IN LISTS _forge_sender_markers)
    if(${_forge_marker})
        set(FORGE_SENDERS_PARTIAL TRUE)
        break()
    endif()
endforeach()
unset(_forge_marker)

# The task cohort of <execution>: the task family, the parallel scheduler
# family and the replacement SPI they share. Each is observed on its own, by
# name. A using-declaration names an entity without asking for a complete
# class, a default template argument or a definition, so a forward
# declaration is seen and nothing is instantiated. It sits in a namespace of
# its own, where no global name can conflict with it. These are declaration
# checks: they do not link.
macro(_forge_probe_execution_name _result _qualified_name)
    _forge_check_native_declaration("
    #include <execution>
    namespace forge_probe_scope {
    using ${_qualified_name};
    }
    int main() { return 0; }
" ${_result})
endmacro()
# A library can declare only a signature query or its associated concepts
# before it advertises the feature macro or any of the usual core markers.
if(NOT FORGE_SENDERS_PARTIAL)
    foreach(_forge_signature_name IN ITEMS get_completion_signatures dependent_sender dependent_sender_error)
        unset(_forge_signature_declared CACHE)
        _forge_probe_execution_name(_forge_signature_declared std::execution::${_forge_signature_name})
        if(_forge_signature_declared)
            set(FORGE_SENDERS_PARTIAL TRUE)
            break()
        endif()
    endforeach()
    unset(_forge_signature_declared CACHE)
    unset(_forge_signature_name)
endif()
macro(_forge_probe_execution_macro _result _macro_name)
    _forge_check_native_declaration("
    #include <execution>
    #if defined(__has_include)
    #if __has_include(<version>)
    #include <version>
    #endif
    #endif
    #if !defined(${_macro_name})
    #error no ${_macro_name}
    #endif
    int main() { return 0; }
" ${_result})
endmacro()

# Each row supplies both the declaration check and the diagnostic spelling.
macro(_forge_probe_execution_marker _family _key _name)
    set(_forge_marker_result FORGE_${_family}_PARTIAL_${_key})
    if("${_key}" STREQUAL "MACRO")
        _forge_probe_execution_macro(${_forge_marker_result} ${_name})
    elseif("${_family}" STREQUAL "PARALLEL_SPI")
        _forge_probe_execution_name(${_forge_marker_result}
            std::execution::parallel_scheduler_replacement::${_name})
    else()
        _forge_probe_execution_name(${_forge_marker_result} std::execution::${_name})
    endif()
    if(${_forge_marker_result})
        string(TOLOWER "${_family}" _forge_marker_family)
        list(APPEND _forge_${_forge_marker_family}_markers "${_name}")
    endif()
endmacro()

set(_forge_task_markers "")
set(_forge_parallel_scheduler_markers "")
set(_forge_parallel_spi_markers "")
_forge_probe_execution_marker(TASK MACRO __cpp_lib_task)
_forge_probe_execution_marker(TASK TASK task)
_forge_probe_execution_marker(TASK TASK_SCHEDULER task_scheduler)
_forge_probe_execution_marker(TASK WITH_ERROR with_error)
_forge_probe_execution_marker(PARALLEL_SCHEDULER MACRO __cpp_lib_parallel_scheduler)
_forge_probe_execution_marker(PARALLEL_SCHEDULER TYPE parallel_scheduler)
_forge_probe_execution_marker(PARALLEL_SCHEDULER GETTER get_parallel_scheduler)
_forge_probe_execution_marker(PARALLEL_SPI RECEIVER_PROXY receiver_proxy)
_forge_probe_execution_marker(PARALLEL_SPI BULK_ITEM_RECEIVER_PROXY bulk_item_receiver_proxy)
_forge_probe_execution_marker(PARALLEL_SPI BACKEND parallel_scheduler_backend)
_forge_probe_execution_marker(PARALLEL_SPI QUERY query_parallel_scheduler_backend)
unset(_forge_marker_result)
unset(_forge_marker_family)

foreach(_forge_family IN ITEMS TASK PARALLEL_SCHEDULER PARALLEL_SPI)
    string(TOLOWER "${_forge_family}" _forge_family_lower)
    if(_forge_${_forge_family_lower}_markers)
        set(FORGE_${_forge_family}_PARTIAL TRUE)
        list(JOIN _forge_${_forge_family_lower}_markers ", " _forge_${_forge_family_lower}_markers)
    else()
        set(FORGE_${_forge_family}_PARTIAL FALSE)
    endif()
endforeach()
unset(_forge_family)
unset(_forge_family_lower)
