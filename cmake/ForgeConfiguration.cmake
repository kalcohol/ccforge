include("${CMAKE_CURRENT_LIST_DIR}/ForgeProbeFingerprint.cmake")

# One decision set per configure, independent of directory/function scope.
function(_forge_check_configuration out_var)
    _forge_collect_probe_inputs(_inputs _environment "${CMAKE_CXX_STANDARD}")
    list(APPEND _inputs CMAKE_CXX_STANDARD
        FORGE_ROOT_DIR FORGE_INCLUDE_DIR FORGE_BACKPORT_DIR FORGE_CMAKE_DIR _FORGE_PROVIDER_SOURCE_DIR
        FORGE_ENABLE_EXTENSIONS)
    set(_extension_inputs
        FORGE_ENABLE_FORGE_RUNTIME FORGE_ENABLE_FORGE_RESOURCE_POLICY
        FORGE_ENABLE_FORGE_IO FORGE_ENABLE_FORGE_IO_URING _FORGE_RECIPE_INCLUDE_DIR)
    # Recipes use a separate include root, visible only via forge::recipes.
    # An installed package publishes exactly what its producer selected.
    set(_FORGE_RECIPE_INCLUDE_DIR "")
    if(FORGE_ENABLE_EXTENSIONS)
        if(DEFINED _CCFORGE_PACKAGE_PREFIX)
            set(_FORGE_RECIPE_INCLUDE_DIR "${_CCFORGE_PACKAGE_RECIPE_DIR}")
        elseif(IS_DIRECTORY "${FORGE_ROOT_DIR}/recipes/include/forge/recipes")
            set(_FORGE_RECIPE_INCLUDE_DIR "${FORGE_ROOT_DIR}/recipes/include")
        endif()

        # The extension module runs after forge::std is ready. Compare the
        # effective defaults here, before that module declares the options.
        list(APPEND _inputs ${_extension_inputs})
        foreach(_key IN LISTS _extension_inputs)
            if(NOT DEFINED ${_key})
                if(_key MATCHES "^FORGE_ENABLE_FORGE_IO")
                    set(${_key} AUTO)
                else()
                    set(${_key} ON)
                endif()
            endif()
        endforeach()
    endif()
    set(_FORGE_RECIPE_INCLUDE_DIR "${_FORGE_RECIPE_INCLUDE_DIR}" PARENT_SCOPE)
    foreach(_feature SIMD SENDERS CONSTANT_WRAPPER MDSPAN_PADDED_LAYOUTS SUBMDSPAN LINALG HIVE)
        list(APPEND _inputs FORGE_FORCE_${_feature}_BACKPORT)
    endforeach()
    foreach(_name IN LISTS _environment)
        list(APPEND _inputs "environment:${_name}")
    endforeach()
    _forge_collect_backport_probe_sources(_probe_sources)
    _forge_collect_probe_content(_runtime_content
        "${_FORGE_CURRENT_LIST_DIR}/forge.cmake"
        "${FORGE_CMAKE_DIR}/ForgeExtensions.cmake"
        "${FORGE_CMAKE_DIR}/probes/ForgeProbeDependencies.cmake")
    _forge_collect_probe_content(_backport_content
        "${FORGE_CMAKE_DIR}/ForgeBackportProbes.cmake" ${_probe_sources})
    # Keep diagnostics compact while retaining all resolved paths and digests.
    string(SHA256 _content_runtime "${_runtime_content}")
    string(SHA256 _content_backport "${_backport_content}")
    list(APPEND _inputs content:runtime content:backport)
    get_property(_previous_inputs GLOBAL PROPERTY _FORGE_CONFIGURATION_INPUTS)
    list(APPEND _inputs ${_previous_inputs})
    list(REMOVE_DUPLICATES _inputs)
    list(SORT _inputs)
    get_property(_previous GLOBAL PROPERTY _FORGE_CONFIGURATION_FINGERPRINT)
    set(_payload "")
    set(_differences "")
    foreach(_input IN LISTS _inputs)
        # Extension settings cannot differ when they apply on just one side.
        if(_input IN_LIST _extension_inputs AND (NOT FORGE_ENABLE_EXTENSIONS
                OR (_previous AND NOT _input IN_LIST _previous_inputs)))
            continue()
        endif()
        if(_input MATCHES "^content:(.+)$")
            set(_value "${_content_${CMAKE_MATCH_1}}")
        elseif(_input MATCHES "^environment:(.+)$")
            set(_value "$ENV{${CMAKE_MATCH_1}}")
        else()
            _forge_normalize_probe_input(_value "${_input}")
        endif()
        string(LENGTH "${_value}" _length)
        string(APPEND _payload "${_input}:${_length}:${_value}")
        if(_previous)
            get_property(_old GLOBAL PROPERTY _FORGE_CONFIGURATION_${_input})
            if(NOT "${_old}" STREQUAL "${_value}")
                string(APPEND _differences "\n  ${_input}: '${_old}' -> '${_value}'")
            endif()
        else()
            set_property(GLOBAL PROPERTY _FORGE_CONFIGURATION_${_input} "${_value}")
        endif()
    endforeach()
    string(SHA256 _fingerprint "${_payload}")
    if(_previous AND NOT _previous STREQUAL _fingerprint)
        message(FATAL_ERROR
            "CC Forge configuration changed after first inclusion:${_differences}\nUse identical settings for all inclusions, or separate build trees.")
    endif()
    set_property(GLOBAL PROPERTY _FORGE_CONFIGURATION_INPUTS "${_inputs}")
    set_property(GLOBAL PROPERTY _FORGE_CONFIGURATION_FINGERPRINT "${_fingerprint}")
    set(${out_var} "${_previous}" PARENT_SCOPE)
endfunction()

# Imported public names survive install(EXPORT) in a downstream source
# project. Preserve the two original local targets for source-tree consumers.
function(_forge_header_target out name)
    set(_public "forge::${name}")
    if(TARGET ${_public})
        message(FATAL_ERROR "CC Forge cannot create ${_public} because that target already exists")
    endif()
    add_library(${_public} INTERFACE IMPORTED GLOBAL)
    if(_FORGE_PACKAGE_MODE OR ARGC EQUAL 2)
        set(${out} "${_public}" PARENT_SCOPE)
        return()
    endif()
    set(_local "${ARGV2}")
    if(NOT TARGET ${_local})
        add_library(${_local} INTERFACE)
    endif()
    target_link_libraries(${_public} INTERFACE ${_local})
    set(${out} "${_local}" PARENT_SCOPE)
endfunction()

# Inspect direct link entries once the parent and siblings have defined their
# consumers. An interface dependency does not forward an object library's
# objects. Do not diagnose it by following INTERFACE_LINK_LIBRARIES.
function(_forge_check_parallel_consumers)
    set(pending "${CMAKE_SOURCE_DIR}")
    set(visited "")
    set(targets "")
    while(pending)
        list(POP_BACK pending directory)
        # SUBDIRECTORIES names sources, which a project may add more than once.
        if(directory IN_LIST visited)
            continue()
        endif()
        list(APPEND visited "${directory}")
        get_property(local_targets DIRECTORY "${directory}" PROPERTY BUILDSYSTEM_TARGETS)
        get_property(children DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
        list(APPEND targets ${local_targets})
        list(APPEND pending ${children})
    endwhile()
    foreach(consumer IN LISTS targets)
        get_target_property(kind "${consumer}" TYPE)
        if(NOT kind MATCHES "^(STATIC|MODULE)_LIBRARY$")
            continue()
        endif()
        get_property(links TARGET "${consumer}" PROPERTY LINK_LIBRARIES)
        # Unwrap build-time names. Strip unresolved expressions before
        # splitting the list: an inactive branch can itself contain a list.
        string(REGEX REPLACE
            "[$]<(1|BUILD_INTERFACE|BUILD_LOCAL_INTERFACE|LINK_ONLY|TARGET_NAME|TARGET_NAME_IF_EXISTS):([^<>$]+)>"
            "\\2" links "${links}")
        string(GENEX_STRIP "${links}" links)
        foreach(link IN LISTS links)
            if(NOT TARGET "${link}")
                continue()
            endif()
            get_target_property(backing "${link}" ALIASED_TARGET)
            if(NOT link STREQUAL "forge_std_parallel_scheduler"
                    AND NOT backing STREQUAL "forge_std_parallel_scheduler")
                continue()
            endif()
            if(kind STREQUAL "STATIC_LIBRARY")
                message(WARNING
                    "CC Forge: STATIC_LIBRARY '${consumer}' links forge::std_parallel_scheduler directly. "
                    "Archive extraction can change provider selection. Link '${consumer}' to forge::std "
                    "and link forge::std_parallel_scheduler PRIVATE to the final executable or resident shared library.")
            else()
                message(FATAL_ERROR
                    "CC Forge: MODULE_LIBRARY '${consumer}' links forge::std_parallel_scheduler directly. "
                    "Worker threads can outlive an unloaded module. Link '${consumer}' to forge::std "
                    "and move scheduling into the host executable or a resident shared library "
                    "linked PRIVATE to forge::std_parallel_scheduler.")
            endif()
            break()
        endforeach()
    endforeach()
endfunction()

# Only CMake's compile-usage propagation determines which TUs see this guard.
# In particular, a static library's PRIVATE dependencies are link-only for its
# consumers and must not impose a language check on those consumers.
function(_forge_add_language_guard)
    set(FORGE_PROBE_CXX_STANDARD "${CMAKE_CXX_STANDARD}")
    set(FORGE_PROBE_CXX_STANDARD "${CMAKE_CXX_STANDARD}" PARENT_SCOPE)
    set_property(GLOBAL PROPERTY _FORGE_PROBE_CXX_STANDARD "${CMAKE_CXX_STANDARD}")
    # Compare the actual language era, including draft __cplusplus values and
    # MSVC /std:c++latest, rather than assuming final ISO macro values.
    _forge_select_cxx_standard_compile_option(_option "${CMAKE_CXX_STANDARD}")
    if(NOT _option AND MSVC)
        set(_option "/std:c++latest")
    endif()
    set(CMAKE_REQUIRED_FLAGS "${CMAKE_REQUIRED_FLAGS} ${_option}")
    # Try the requested era first. A later draft flag or /std:c++latest
    # can make the effective mode different. Compile the actual guard for
    # each candidate, so this also works with static try_compile and LTO.
    if(CMAKE_CXX_STANDARD EQUAL 23)
        set(_eras 23 26 29)
    else()
        set(_eras 26 29 23)
    endif()
    set(_header "${CMAKE_BINARY_DIR}/CMakeFiles/CCForgeLanguageGuard.h")
    set(_candidate "${CMAKE_BINARY_DIR}/CMakeFiles/CCForgeLanguageProbe.h")
    foreach(FORGE_PROBE_LANGUAGE_ERA IN LISTS _eras)
        set(FORGE_PROBE_LANGUAGE_MODE "${FORGE_PROBE_LANGUAGE_ERA}")
        if(FORGE_PROBE_LANGUAGE_ERA EQUAL 29)
            set(FORGE_PROBE_LANGUAGE_MODE 2d)
        endif()
        # Do not touch the consumer header if reconfiguration first tries
        # a different era and eventually selects the same one.
        configure_file("${FORGE_CMAKE_DIR}/ForgeLanguageGuard.h.in" "${_candidate}" @ONLY)
        unset(_FORGE_PROBE_LANGUAGE_VALID)
        unset(_FORGE_PROBE_LANGUAGE_VALID CACHE)
        check_cxx_source_compiles("
            #include \"${_candidate}\"
            int main() { return 0; }
        " _FORGE_PROBE_LANGUAGE_VALID)
        if(_FORGE_PROBE_LANGUAGE_VALID)
            configure_file("${FORGE_CMAKE_DIR}/ForgeLanguageGuard.h.in" "${_header}" @ONLY)
            break()
        endif()
    endforeach()
    if(NOT _FORGE_PROBE_LANGUAGE_VALID)
        message(FATAL_ERROR
            "CC Forge could not validate the probe language mode; check the C++ compiler, CMAKE_CXX_STANDARD and probe flags.")
    endif()
    _forge_apply_language_guard(${ARGN})
endfunction()

function(_forge_apply_language_guard)
    set(_header "${CMAKE_BINARY_DIR}/CMakeFiles/CCForgeLanguageGuard.h")
    foreach(_target IN LISTS ARGN)
        set_property(TARGET ${_target} PROPERTY
            FORGE_PROBE_CXX_STANDARD "${CMAKE_CXX_STANDARD}")
        # SHELL keeps -include and its quoted path together during option
        # de-duplication. /FI takes one argument, also for clang-cl frontends.
        # VS may apply CXX options to C in mixed targets; the header is inert in C.
        if(MSVC OR CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
            target_compile_options(${_target} INTERFACE
                "$<$<COMPILE_LANGUAGE:CXX>:/FI${_header}>")
        else()
            target_compile_options(${_target} INTERFACE
                "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include \"${_header}\">")
        endif()
    endforeach()
endfunction()
