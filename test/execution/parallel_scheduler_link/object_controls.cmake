# The installed gate uses the same controls as parallel_backend_object.py,
# built with this consumer's SDK, flags and relocated headers.
set(control_source ../runtime/test_execution_parallel_backend_object_control.cpp)
set(controls destructor initializer ordinary_exit quick_exit)
foreach(control IN LISTS controls)
    standard_object(${control} "${control_source}")
    if(NOT control STREQUAL "destructor")
        string(TOUPPER "${control}" kind)
        target_compile_definitions(${control} PRIVATE FORGE_I1A_${kind}_CONTROL)
    endif()
endforeach()
add_executable(sdk_quick EXCLUDE_FROM_ALL ../compile/test_execution_parallel_backend_at_quick_exit.cpp)
target_link_libraries(sdk_quick PRIVATE forge::std)
set_property(TARGET quick_exit PROPERTY EXCLUDE_FROM_ALL ON)

# Leave the actual P and A untouched. Build private copies of installed P
# omitting one definition at a time. An inherited no-op keeps the class
# concrete without supplying the missing production override.
function(installed_variant name contents)
    set(source "${CMAKE_CURRENT_BINARY_DIR}/${name}.cpp")
    file(WRITE "${source}" "${contents}")
    standard_object(${name} "${source}")
    set(controls ${controls} ${name} PARENT_SCOPE)
endfunction()

file(READ "${src}/default_pool.cpp" production)
string(REGEX REPLACE "(noexcept override [{])[^{}]*[}]" "\\1}" empty_bodies "${production}")
set(backend_base "parallel_scheduler_replacement::parallel_scheduler_backend")
set(declaration "template <class _Policy>\nstruct __backend final : ${backend_base}")
foreach(entry factory schedule schedule_bulk_chunked schedule_bulk_unchunked calls)
    if(entry STREQUAL "factory")
        string(REPLACE "__instance()" "__omitted_instance()" variant "${production}")
    elseif(entry STREQUAL "calls")
        set(variant "${empty_bodies}")
    else()
        string(REGEX MATCH "(void ${entry}[(][^{}]*noexcept override [{])[^{}]*[}]" body "${production}")
        if(NOT body)
            message(FATAL_ERROR "Expected installed override for ${entry}")
        endif()
        set(inherited "struct __omitted : ${backend_base} { ${CMAKE_MATCH_1}} };")
        # Each slot must also reach the engine when the other two are empty.
        string(REPLACE "${CMAKE_MATCH_1}}" "${body}" isolated "${empty_bodies}")
        installed_variant(only_${entry} "${isolated}")
        string(REPLACE "${body}" "" variant "${production}")
        string(REPLACE "${declaration}"
            "${inherited}\ntemplate <class _Policy>\nstruct __backend final : __omitted" variant "${variant}")
    endif()
    installed_variant(omit_${entry} "${variant}")
endforeach()
